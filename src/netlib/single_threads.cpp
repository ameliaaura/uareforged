#include "zndNet.h"

namespace ZNDNet
{

int ZNDSingle::_RecvThread(void *data)
{
    ZNDSingle *_this = (ZNDSingle *)data;

    UDPpacket *inpkt[ZNDNET_TUNE_MAXPKTS + 1];

    if (_this)
    {
        for (int i = 0; i < ZNDNET_TUNE_MAXPKTS; i++)
        {
            inpkt[i] = new UDPpacket;
            inpkt[i]->data = new uint8_t[ZNDNET_BUFF_SIZE];
            inpkt[i]->maxlen = ZNDNET_BUFF_SIZE;
            inpkt[i]->channel = -1;
        }

        inpkt[ZNDNET_TUNE_MAXPKTS] = NULL;

        while (!_this->threadsEnd)
        {
            uint32_t local[ZNDNET_TUNE_MAXPKTS] = {0};
            int numrecv = _this->sockIo.Attached() ? _this->sockIo.RecvV(inpkt, local) : SDLNet_UDP_RecvV(_this->sock, inpkt);

            if (numrecv > 0)
            {
                for(int i = 0; i < numrecv; i++)
                {
                    const NetAddr from = FromIPaddress(inpkt[i]->address);
#ifdef UA_TEST_HOOKS
                    if ( _this->testDeafKey && AddrPortKey(from) == _this->testDeafKey )
                        continue;
                    if ( _this->rendezvous.TestRouterDrops(from) )
                        continue;
#endif
                    // a STUN answer to this socket's probe, or a punch datagram: taken by the rendezvous, never passed on
                    if ( _this->RendezvousTap(from, inpkt[i]) )
                        continue;
                    // a question from the home network to this co-op host (src/lan_find_net.h): answered here, never passed on
                    if ( _this->ForeignTake(from, inpkt[i]) )
                        continue;
                    _this->RecvTake(inpkt[i], from, NetAddr::V4Net(local[i], 0));
                }
            }

            // the IPv6 socket, read the same way after the IPv4 one (its packets were copied: the slots are free again)
            int numrecv6 = 0;
            if ( _this->sock6.Opened() )
            {
                NetAddr from6[ZNDNET_TUNE_MAXPKTS], local6[ZNDNET_TUNE_MAXPKTS];
                numrecv6 = _this->sock6.RecvV(inpkt, from6, local6);
                for (int i = 0; i < numrecv6; i++)
                {
#ifdef UA_TEST_HOOKS
                    if ( _this->testV6Deaf || (_this->testDeafKey && AddrPortKey(from6[i]) == _this->testDeafKey) )
                        continue;
                    if ( _this->rendezvous.TestRouterDrops(from6[i]) )
                        continue;
#endif
                    _this->RecvTake6(inpkt[i], from6[i], local6[i]);
                }
            }

            const int got = (numrecv > 0 ? numrecv : 0) + (numrecv6 > 0 ? numrecv6 : 0);
            if (got > 0)
                SDL_Delay( got >= ZNDNET_TUNE_MAXPKTS ? 0 : ZNDNET_TUNE_MAXDELAY - ( ZNDNET_TUNE_MAXDELAY * got / ZNDNET_TUNE_MAXPKTS ) );
            else
                SDL_Delay(ZNDNET_TUNE_MAXDELAY);
        }

        for (int i = 0; i < ZNDNET_TUNE_MAXPKTS; i++)
        {
            delete[] inpkt[i]->data;
            delete inpkt[i];
        }
    }

    return 0;
}


int ZNDSingle::_SendThread(void *data)
{
    ZNDSingle *_this = (ZNDSingle *)data;

    uint32_t loop = 1;
    bool lastloop = false;
    UDPpacket pkt;
    const uint32_t SES_CHANNELS = ZNDNET_SES_USERS_MAX * ZNDNET_USER_SCHNLS;

    if (_this)
    {
        std::vector<uint8_t> sendBuffer(ZNDNET_BUFF_SIZE);
        std::vector<uint32_t> syncThings(SES_CHANNELS + 1, 0);

        pkt.data = sendBuffer.data();
        pkt.maxlen = ZNDNET_BUFF_SIZE;
        pkt.channel = -1;

        while ( !_this->threadsEnd || !lastloop)
        {
            if (_this->threadsEnd)
                lastloop = true;

            size_t pending = 0;

            if (SDL_LockMutex(_this->sendModifyMutex) == 0)
            {
                _this->Send_TakeNew();
                SendingList::iterator it = _this->sendWork.begin();
                size_t sendedBytes = 0;

                while (!_this->threadsEnd || lastloop)
                {
                    if (it == _this->sendWork.end())
                    {
                        it = _this->Send_TakeNew();   // what came in while this list was sent, in this same pass
                        if (it == _this->sendWork.end())
                            break;
                    }

                    if (sendedBytes >= ZNDNET_TUNE_SEND_MAXDATA)
                    {
                        sendedBytes = 0;
                        SDL_Delay(ZNDNET_TUNE_SEND_DELAY);
                    }

                    SendingData* dta = (*it);
                    const NetAddr to = dta->addr.addr;   // (dta may be handed to the confirm queue before its datagram leaves)

                    if (lastloop) //Skip not system packets
                    {
                        if (!(dta->flags & PKT_FLAG_SYSTEM))
                        {
                            it++;
                            continue;
                        }
                    }

                    if (dta->flags & PKT_FLAG_SYSTEM)
                    {
                        if ( PrepareOutPacket(*dta, pkt) == 1 )
                        {
                            sendedBytes += pkt.len;
                            _this->NoteSendResult( _this->SockSend(&pkt, to), to );
                        }

                        delete dta;
                        it = _this->sendWork.erase(it);
                    }
                    else
                    {
                        uint32_t syncID = dta->schnl;

                        if (syncID == PKT_NO_CHANNEL || syncID > SES_CHANNELS)
                            syncID = SES_CHANNELS;

                        bool async = (dta->schnl == PKT_NO_CHANNEL) || (dta->flags & PKT_FLAG_ASYNC);

                        if ( async || syncThings[ syncID ] != loop )
                        {
                            if (!async)
                                syncThings[ syncID ] = loop; // Mark this channel has sent data on this loop

                            uint8_t res = PrepareOutPacket(*dta, pkt);

                            if ( res != 0 )
                            {
                                sendedBytes += pkt.len;

                                if (res == 1) //All data send
                                {
                                    it = _this->sendWork.erase(it);

                                    // a guaranteed message waits for its receipt from before its last datagram leaves (a receipt that
                                    // comes back at once finds it); this thread does not touch it after that (the datagram is a copy)
                                    if ( (dta->flags & PKT_FLAG_GARANT) && dta->tr_cnt )
                                    {
                                        dta->timeout = TIMEOUT_GARANT + _this->ttime.GetTicks();

                                        if ( SDL_LockMutex(_this->confirmQueueMutex) == 0 )
                                        {
                                            _this->confirmQueue.push_back(dta);
                                            SDL_UnlockMutex(_this->confirmQueueMutex);
                                        }
                                        else
                                            delete dta;
                                    }
                                    else
                                        delete dta;
                                }
                                else // Not all data was send, keep it for next loop
                                {
                                    it++;
                                }

                                _this->NoteSendResult( _this->SockSend(&pkt, to), to );
                            }
                            else
                            {
                                it = _this->sendWork.erase(it);
                                delete dta;
                            }
                        }
                        else
                            it++;

                    }
                }

                _this->Send_TakeNew();
                pending = _this->sendWork.size();
                SDL_UnlockMutex(_this->sendModifyMutex);
            }

            loop++;

            if (pending)
            {
                if ( pending > ZNDNET_TUNE_MAXPKTS)
                    SDL_Delay( 0 );
                else
                    SDL_Delay( ZNDNET_TUNE_MAXDELAY - (ZNDNET_TUNE_MAXDELAY * pending / ZNDNET_TUNE_MAXPKTS));
            }
            else
                SDL_Delay(ZNDNET_TUNE_MAXDELAY);
        }
    }

    return 0;
}


int ZNDSingle::_UpdateThread(void *data)
{
    ZNDSingle *_this = (ZNDSingle *)data;

    while (!_this->threadsEnd)
    {
        uint32_t pktsRecv = 0;

        uint64_t forceBrake = _this->ttime.GetTicks() + TIMEOUT_CLI_RECV_MAX;

        //This type is needed often work with client-side things -> do sync locks for every packet.
        while (_this->ttime.GetTicks() < forceBrake)
        {
            InRawPkt *ipkt = _this->Recv_PopInRaw();
            if (!ipkt)
                break; // If no more packets -> do another things

            pktsRecv++;

            if (SDL_LockMutex(_this->eSyncMutex) == 0)
            {
                Pkt * pkt = _this->Recv_PreparePacket(ipkt);
                if (pkt)
                {

                    if (pkt->flags & PKT_FLAG_SYSTEM)
                        _this->ProcessSystemPkt(pkt);
                    else
                    {
                        if (_this->Recv_Accept(pkt))   // (acknowledged; a repeat of a delivered message goes no further)
                            _this->ProcessRegularPkt(pkt);
                    }

                    delete pkt;
                }
                SDL_UnlockMutex(_this->eSyncMutex);
            }
        }

        if (SDL_LockMutex(_this->eSyncMutex) == 0)
        {
            _this->InterprocessUpdate();
            SDL_UnlockMutex(_this->eSyncMutex);
        }

        _this->RendezvousSend();   // a probe's STUN requests, a punch's datagrams (src/netlib/rendezvous.h)

        if (pktsRecv > ZNDNET_TUNE_MAXPKTS)
            SDL_Delay(1);
        else
            SDL_Delay(1 + ZNDNET_TUNE_MAXDELAY - ZNDNET_TUNE_MAXDELAY * pktsRecv / ZNDNET_TUNE_MAXPKTS);
    }

    SDL_WaitThread(_this->recvThread, NULL);
    SDL_WaitThread(_this->sendThread, NULL);

    _this->recvThread = NULL;
    _this->sendThread = NULL;

    _this->ME.status = NetUser::STATUS_DISCONNECTED;

    _this->Send_Clear();
    _this->Confirm_Clear();
    _this->Pending_Clear();
    _this->Recv_Clear();

    _this->sockIo.Detach();
    SDLNet_UDP_Close(_this->sock);
    _this->sock6.Close();

    return 0;
}


}
