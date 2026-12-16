#include "zndNet.h"

namespace ZNDNet
{

int ZNDClient::_RecvThread(void *data)
{
    ZNDClient *_this = (ZNDClient *)data;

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
            int numrecv = SDLNet_UDP_RecvV(_this->sock, inpkt);

            if (numrecv > 0)
            {
                for(int i = 0; i < numrecv; i++)
                {
#ifdef UA_TEST_HOOKS
                    if ( _this->cTestDeaf )
                        continue;
#endif
                    // a STUN answer to this socket's probe, or a punch datagram: taken by the rendezvous, never passed on
                    const NetAddr from = FromIPaddress(inpkt[i]->address);
                    if ( _this->RendezvousTap(from, inpkt[i]) )
                        continue;
                    // only the host's address (with two ways and no decision yet: either of them)
                    if ( _this->cCand.Takes(from) )
                        _this->Recv_PushInRaw( new InRawPkt(inpkt[i], from) );
                }
            }

            // the IPv6 socket (open only when the host has an IPv6 address), read after the IPv4 one
            int numrecv6 = 0;
            if ( _this->sock6.Opened() )
            {
                NetAddr from6[ZNDNET_TUNE_MAXPKTS], local6[ZNDNET_TUNE_MAXPKTS];
                numrecv6 = _this->sock6.RecvV(inpkt, from6, local6);
                for (int i = 0; i < numrecv6; i++)
                {
#ifdef UA_TEST_HOOKS
                    if ( _this->cTestDeaf )
                        continue;
#endif
                    if ( _this->cCand.Takes(from6[i]) && !_this->RendezvousTap(from6[i], inpkt[i]) )
                        _this->Recv_PushInRaw( new InRawPkt(inpkt[i], from6[i]) );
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


int ZNDClient::_SendThread(void *data)
{
    ZNDClient *_this = (ZNDClient *)data;

    uint32_t loop = 1;
    bool lastloop = false;
    UDPpacket pkt;

    if (_this)
    {
        std::vector<uint8_t> sendBuffer(ZNDNET_BUFF_SIZE);
        std::vector<uint32_t> syncThings(ZNDNET_USER_SCHNLS + 1, 0); // +extra channel for incorrect channels

        pkt.data = sendBuffer.data();
        pkt.maxlen = ZNDNET_BUFF_SIZE;
        pkt.channel = -1;

        while (!_this->threadsEnd || !lastloop)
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
                        if ( PrepareOutPacket(*dta, pkt, _this->sysToken) == 1 )
                        {
                            sendedBytes += pkt.len;
                            _this->NoteSendResult( _this->SockSend(&pkt, to), to );
                        }

                        delete dta;
                        it = _this->sendWork.erase(it);
                    }
                    else
                    {
                        uint32_t syncID = dta->uchnl;

                        if (syncID == PKT_CHNL_NOT_SET || syncID > ZNDNET_USER_SCHNLS)
                            syncID = ZNDNET_USER_SCHNLS;

                        bool async = (dta->schnl == PKT_NO_CHANNEL) || (dta->flags & PKT_FLAG_ASYNC);

                        if ( async || syncThings[ syncID ] != loop )
                        {
                            if (!async)
                                syncThings[ syncID ] = loop; // Mark this channel has sent data on this loop

                            uint8_t res = PrepareOutPacket(*dta, pkt, _this->sysToken);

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



int ZNDClient::_UpdateThread(void *data)
{
    ZNDClient *_this = (ZNDClient *)data;

    while (!_this->threadsEnd)
    {
        uint32_t pktsRecv = 0;
#ifdef UA_TEST_HOOKS
        _this->SockFlushDelayed();
#endif

        if (SDL_LockMutex(_this->eSyncMutex) == 0)
        {
            uint64_t forceBrake = _this->ttime.GetTicks() + TIMEOUT_CLI_RECV_MAX;
            // once this attempt's end is recorded nothing more is taken (the first cause stands)
            while (_this->ttime.GetTicks() < forceBrake && _this->EndCause() == END_NONE)
            {
                InRawPkt *ipkt = _this->Recv_PopInRaw();
                if (!ipkt)
                    break; // If no more packets -> do another things

                // A datagram from the other address may already have been queued before the decision.
                if ( !_this->cCand.Takes(ipkt->addr) )
                {
                    delete ipkt;
                    continue;
                }
                pktsRecv++;
                _this->cLastHeard = _this->ttime.GetTicks();

                Pkt * pkt = _this->Recv_PreparePacket(ipkt);
                if (pkt)
                {
                    if (pkt->flags & PKT_FLAG_SYSTEM)
                    {
                        _this->ProcessSystemPkt(pkt);
                    }
                    else
                    {
                        if (_this->Recv_Accept(pkt))   // (acknowledged; a repeat of a delivered message goes no further)
                            _this->ProcessRegularPkt(pkt);
                    }

                    delete pkt;
                }
            }

            if (_this->EndCause() == END_NONE)
                _this->InterprocessUpdate();   // (its timeout check only while no cause is recorded)

            SDL_UnlockMutex(_this->eSyncMutex);
        }

        _this->RendezvousSend();   // a probe's STUN requests (src/netlib/rendezvous.h)

        if (pktsRecv > ZNDNET_TUNE_MAXPKTS)
            SDL_Delay(1);
        else
            SDL_Delay(1 + ZNDNET_TUNE_MAXDELAY - ZNDNET_TUNE_MAXDELAY * pktsRecv / ZNDNET_TUNE_MAXPKTS);

    }

    SDL_WaitThread(_this->recvThread, NULL);
    SDL_WaitThread(_this->sendThread, NULL);

    _this->recvThread = NULL;
    _this->sendThread = NULL;

    _this->cME.status = NetUser::STATUS_DISCONNECTED;

    _this->Send_Clear();
    _this->Confirm_Clear();
    _this->Pending_Clear();
    _this->Recv_Clear();

#ifdef UA_TEST_HOOKS
    // a slow link's datagrams still held (UA_TEST_SEND_DELAY_MS) leave now, before the socket closes: the leaving
    // message among them reaches the host, as it would on a real slow link, instead of dying with the test hook
    _this->SockFlushDelayed(true);
#endif
    SDLNet_UDP_Close(_this->sock);
    _this->sock6.Close();

    return 0;
}

}
