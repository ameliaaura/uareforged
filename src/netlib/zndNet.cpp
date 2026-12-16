#include <cerrno>
#include "zndNet.h"
#include <regex>
#include <atomic>
#include <vector>


namespace ZNDNet
{

ZNDNet::ZNDNet(const std::string &servstring)
{
    mode = MODE_UNKNOWN;
    servString = servstring;

    threadsEnd = true;

    updateThread = NULL;

    recvThread = NULL;
    recvPktListMutex = SDL_CreateMutex();

    sendThread = NULL;
    sendPktListMutex = SDL_CreateMutex();

    //confirmPktList.clear();
    confirmQueueMutex = SDL_CreateMutex();

    eSyncMutex = SDL_CreateMutex();

    eEventMutex = SDL_CreateMutex();
    eEventDataSize = 0;
    eEventNextID = 0;
    eEventWaitLock = 0;

    sendModifyMutex = SDL_CreateMutex();
    pinMutex = SDL_CreateMutex();
}

ZNDNet::~ZNDNet()
{
    Stop();

    // what is still queued is this object's: the update thread frees its queues when it ends, but a send pushed after
    // that (or by an object whose threads never ran) would otherwise be lost with the object. No thread runs any more
    Send_Clear();
    Confirm_Clear();
    Pending_Clear();
    Recv_Clear();
    Events_Clear();

    SDL_DestroyMutex(recvPktListMutex);
    SDL_DestroyMutex(sendPktListMutex);
    SDL_DestroyMutex(confirmQueueMutex);
    SDL_DestroyMutex(eSyncMutex);
    SDL_DestroyMutex(eEventMutex);
    SDL_DestroyMutex(sendModifyMutex);
    SDL_DestroyMutex(pinMutex);
}



uint64_t ZNDNet::GenerateID()
{
    // never the same id twice in this program, even if two clock reads agree (a seat binding and every piece of work
    // queued for it are keyed by this id: src/net_seats.h Binding)
    static std::atomic<uint64_t> last(0);
    uint64_t want = 1 + SDL_GetPerformanceCounter();
    uint64_t prev = last.load();
    for (;;)
    {
        const uint64_t v = want > prev ? want : prev + 1;
        if ( last.compare_exchange_weak(prev, v) )
            return v;
    }
}



void ZNDNet::CorrectName(std::string &name)
{
    if (name.size() > ZNDNET_USER_NAME_MAX)
        name.resize(ZNDNET_USER_NAME_MAX);

    for(size_t i = 0; i < name.size(); i++)
    {
        char chr = name[i];
        chr &= 0x7F;
        if (chr < ' ' || chr == 0x7F)
            chr = ' ';
        name[i] = chr;
    }

    if ( name.find_first_not_of(' ') == std::string::npos )
        name = "PLAYER";   // an empty or all-space name cannot be told apart in a list
}


SendingData *ZNDNet::MkSendingData(NetUser *usr, RefData *data, uint8_t flags, uint32_t chnl)
{
    SendingData *dta = new SendingData(usr->addr, usr->GetSeq(), data, flags);
    dta->SetChannel(usr->__idx, chnl);
    return dta;
}


// The confirm queue is filled by the send thread and walked by the update thread: every walk holds its lock (a walk
// without it could follow a link the send thread is writing). Nothing is sent or deleted while it is held.
// Each address keeps at most ZNDNET_MAX_CONFIRM_ADDR sends waiting for their receipt: past that its oldest are let go
// (a receiver that never confirms cannot make this list, and every search of it, grow for the whole game).
void ZNDNet::ConfirmQueueCheck()
{
    uint64_t tcur = ttime.GetTicks();
    std::vector<SendingData *> due, gone;

    if ( SDL_LockMutex(confirmQueueMutex) == 0 )
    {
        std::unordered_map<uint64_t, uint32_t> perAddr;
        for (SendingList::reverse_iterator it = confirmQueue.rbegin(); it != confirmQueue.rend(); it++)
            perAddr[AddrPortKey((*it)->addr.addr)]++;

        for (SendingList::iterator it = confirmQueue.begin(); it != confirmQueue.end(); )
        {
            uint32_t &n = perAddr[AddrPortKey((*it)->addr.addr)];
            if ( n > ZNDNET_MAX_CONFIRM_ADDR )
            {
                n--;   // (front = oldest)
                gone.push_back(*it);
                it = confirmQueue.erase(it);
            }
            else if (tcur >= (*it)->timeout)
            {
                due.push_back(*it);
                it = confirmQueue.erase(it);
            }
            else
                it++;
        }
        SDL_UnlockMutex(confirmQueueMutex);
    }

    for (SendingData *dta : due)
        Send_RetryData(dta);
    for (SendingData *dta : gone)
        delete dta;
}

void ZNDNet::PendingCheck()
{
    uint64_t tcur = ttime.GetTicks();

    for (PartedList::iterator it = pendingPkt.begin(); it != pendingPkt.end();)
    {
        if (tcur >= (*it)->timeout)
        {
            InPartedPkt *pkt = *it;
            if ( (pkt->flags & PKT_FLAG_GARANT) && pkt->retry > 0 )
            {
                size_t upto = pkt->RetryUpTo();
                if (!upto)
                {
                    it = pendingPkt.erase(it);
                    delete pkt;
                }
                else
                {
                    pkt->retry--;
                    pkt->timeout = tcur + TIMEOUT_PENDING_GARANT;
                    SendRetry(pkt->ipseq.seq, pkt->ipseq.addr, pkt->nextOff, upto);
                }
            }
            else
            {
                it = pendingPkt.erase(it);
                delete pkt;
            }
        }
        else
            it++;
    }
}

void ZNDNet::ConfirmReceive(AddrSeq _seq)
{
    SendingData *found = NULL;

    if ( SDL_LockMutex(confirmQueueMutex) == 0 )
    {
        for (SendingList::iterator it = confirmQueue.begin(); it != confirmQueue.end(); it++)
        {
            if ((*it)->addr == _seq)
            {
                found = *it;
                confirmQueue.erase(it);
                break;
            }
        }
        SDL_UnlockMutex(confirmQueueMutex);
    }

    delete found;
}

// A receiver asks for missing pieces of a guaranteed message: at most RETRY_REQ_MAX requests are answered per message,
// each with at most RETRY_REQ_PARTS pieces (a request cannot make this side send a large message over and over)
void ZNDNet::ConfirmRetry(AddrSeq _seq, uint32_t from, uint32_t to)
{
    if (to <= from)
        return;

    SendingData *found = NULL;

    if ( SDL_LockMutex(confirmQueueMutex) == 0 )
    {
        for (SendingList::iterator it = confirmQueue.begin(); it != confirmQueue.end(); it++)
        {
            SendingData *dta = *it;
            if (dta->addr == _seq)
            {
                if (dta->pdata->size() > from && dta->pdata->size() >= to && dta->retryReq > 0)
                {
                    dta->retryReq--;
                    found = dta;
                    confirmQueue.erase(it);
                }
                break;
            }
        }
        SDL_UnlockMutex(confirmQueueMutex);
    }

    const uint32_t span = RETRY_REQ_PARTS * (PktMax(_seq.addr) - HDR_OFF_PART_DATA - HDR_TOKEN_SZ);
    if ( to - from > span )
        to = from + span;

    if (found)
        Send_RetryData(found, from, to, false);
}

void ZNDNet::SendDelivered(uint32_t _seqid, const NetAddr &addr)
{
    RefDataWStream *dat = RefDataWStream::create();
    dat->writeU8(SYS_MSG_DELIVERED);
    dat->writeU32(_seqid);
    AppendToken(dat);

    Send_PushData( new SendingData(addr, 0, dat, PKT_FLAG_SYSTEM) );
}

bool ZNDNet::Recv_TakeRegular(Pkt *pkt, RecvSeen *seen)
{
    if ( !(pkt->flags & PKT_FLAG_GARANT) )
        return true;
    SendDelivered(pkt->seqid, pkt->addr);   // a copy too: its first receipt may be the one that was lost
    if ( seen && !seen->Take(pkt->seqid) )
    {
        rxRepeats++;
        return false;
    }
    return true;
}

void ZNDNet::SendRetry(uint32_t _seqid, const NetAddr &addr, uint32_t nextOff, uint32_t upto)
{
    RefDataWStream *dat = RefDataWStream::create();
    dat->writeU8(SYS_MSG_RETRY);
    dat->writeU32(_seqid);
    dat->writeU32(nextOff);
    dat->writeU32(upto);
    AppendToken(dat);

    Send_PushData( new SendingData(addr, 0, dat, PKT_FLAG_SYSTEM) );
}




// The queue the game reads. Bounded (EVENTS_MAX events, EVENTS_DATA_MAX bytes). When it is full a player's join,
// leave or connection news is never pushed out (there are only as many as there are joins); data is: the newest data
// of the sender with the most data waiting goes (a sender flooding the host loses its own messages, not the others').
void ZNDNet::Events_Push(Event *evnt)
{
    if (!evnt)
        return;

    if (evnt->size >= EVENTS_DATA_MAX)
    {
        delete evnt;
        return;
    }

    if (SDL_LockMutex(eEventMutex) == 0)
    {
        const bool isData = evnt->type == EVENT_DATA;
        const uint64_t mine = isData ? ((EventData *)evnt)->from : 0;
        while (eEventList.size() >= EVENTS_MAX || (eEventDataSize + evnt->size) >= EVENTS_DATA_MAX)
        {
            // the sender with the most data waiting
            std::unordered_map<uint64_t, uint32_t> waiting;
            uint64_t top = 0;
            uint32_t topN = 0;
            for (Event *e : eEventList)
                if ( e->type == EVENT_DATA )
                {
                    const uint32_t n = ++waiting[((EventData *)e)->from];
                    if ( n > topN )
                    {
                        topN = n;
                        top = ((EventData *)e)->from;
                    }
                }
            if ( isData && (topN == 0 || waiting[mine] >= topN) )
            {
                // this one is from the busiest sender itself (or nothing else can go): it is the one dropped
                eventsDropped++;
                if ( logEvents.Take() )
                {
                    printf("[MP-NET] the game's network queue is full: data from connection %llx dropped (%u so far)\n",
                           (unsigned long long)mine, (unsigned)eventsDropped);
                    fflush(stdout);
                }
                delete evnt;
                SDL_UnlockMutex(eEventMutex);
                return;
            }
            if ( topN == 0 )
                break;   // only news waiting: it all stays (bounded by the joins)
            for (EventList::reverse_iterator it = eEventList.rbegin(); it != eEventList.rend(); it++)
                if ( (*it)->type == EVENT_DATA && ((EventData *)*it)->from == top )
                {
                    Event *tmp = *it;
                    eEventList.erase(std::next(it).base());
                    eEventDataSize -= tmp->size;
                    delete tmp;
                    eventsDropped++;
                    if ( logEvents.Take() )
                    {
                        printf("[MP-NET] the game's network queue is full: data from connection %llx dropped (%u so far)\n",
                               (unsigned long long)top, (unsigned)eventsDropped);
                        fflush(stdout);
                    }
                    break;
                }
        }

        if (eEventWaitLock == 0 && eEventList.empty()) //Check for no more events in list and no wait functions
            eEventNextID = 0; //Clear ID for avoid overflow

        eEventDataSize += evnt->size;
        evnt->__id = eEventNextID;
        eEventList.push_back(evnt);

        eEventNextID++;

        SDL_UnlockMutex(eEventMutex);
    }
}

Event *ZNDNet::Events_Pop()
{
    Event *tmp = NULL;

    if (SDL_LockMutex(eEventMutex) == 0)
    {
        if ( !eEventList.empty() )
        {
            tmp = eEventList.front();
            eEventList.pop_front();

            eEventDataSize -= tmp->size;
        }

        SDL_UnlockMutex(eEventMutex);
    }

    return tmp;
}

void ZNDNet::Events_ClearByType(uint32_t type)
{
    if (SDL_LockMutex(eEventMutex) == 0)
    {
        for(EventList::iterator it = eEventList.begin(); it != eEventList.end();)
        {
            Event *evt = *it;
            if (evt->type == type)
            {
                eEventDataSize -= evt->size;
                it = eEventList.erase(it);
                delete evt;
            }
            else
                it++;
        }
        SDL_UnlockMutex(eEventMutex);
    }
}

void ZNDNet::Events_Clear()
{
    if (SDL_LockMutex(eEventMutex) == 0)
    {
        for(EventList::iterator it = eEventList.begin(); it != eEventList.end(); it = eEventList.erase(it))
            delete (*it);

        eEventDataSize = 0;

        if (eEventWaitLock == 0) //Check No wait functions
            eEventNextID = 0; //Clear ID for avoid overflow

        SDL_UnlockMutex(eEventMutex);
    }
}

Event *ZNDNet::Events_PeekByType(uint32_t type)
{
    if (SDL_LockMutex(eEventMutex) == 0)
    {
        for(EventList::iterator it = eEventList.begin(); it != eEventList.end(); it++)
        {
            Event *evt = *it;
            if (evt->type == type)
            {
                eEventDataSize -= evt->size;

                eEventList.erase(it);
                SDL_UnlockMutex(eEventMutex);

                return evt;
            }
        }
        SDL_UnlockMutex(eEventMutex);
    }
    return NULL;
}

Event *ZNDNet::Events_WaitForMsg(uint32_t type, uint32_t time)
{
    uint32_t nextID = 0;

    if (SDL_LockMutex(eEventMutex) == 0)
    {
        eEventWaitLock++;

        for(EventList::iterator it = eEventList.begin(); it != eEventList.end(); it++)
        {
            Event *evt = *it;
            if (evt->type == type)
            {
                eEventDataSize -= evt->size;
                eEventList.erase(it);
                eEventWaitLock--;
                SDL_UnlockMutex(eEventMutex);
                return evt;
            }
        }

        nextID = eEventNextID;
        SDL_UnlockMutex(eEventMutex);
    }

    //Wait for new events

    uint64_t tmax = ttime.GetTicks() + time;

    while(true)
    {
        SDL_Delay(1);

        if (nextID < eEventNextID) // If new packets arrived
        {
            if (SDL_LockMutex(eEventMutex) == 0) //lock it for iterate
            {
                for(EventList::iterator it = eEventList.begin(); it != eEventList.end(); it++)
                {
                    Event *evt = *it;
                    if (evt->type == type)
                    {
                        eEventDataSize -= evt->size;
                        eEventList.erase(it);
                        eEventWaitLock--;
                        SDL_UnlockMutex(eEventMutex);
                        return evt;
                    }
                }

                nextID = eEventNextID;
                SDL_UnlockMutex(eEventMutex);
            }
        }

        if (time && ttime.GetTicks() >= tmax)
            break;
    }

    eEventWaitLock--;
    return NULL;
}

Event *ZNDNet::Events_PopSystem()
{
    if (SDL_LockMutex(eEventMutex) == 0)
    {
        for(EventList::iterator it = eEventList.begin(); it != eEventList.end(); it++)
        {
            Event *evt = *it;
            if (evt->type != EVENT_DATA)
            {
                eEventDataSize -= evt->size;
                eEventList.erase(it);
                SDL_UnlockMutex(eEventMutex);
                return evt;
            }
        }

        SDL_UnlockMutex(eEventMutex);
    }

    return NULL;
}

void ZNDNet::Confirm_Clear(const NetAddr &addr)
{
    std::vector<SendingData *> gone;

    if ( SDL_LockMutex(confirmQueueMutex) == 0 )
    {
        for (SendingList::iterator it = confirmQueue.begin(); it != confirmQueue.end(); )
        {
            if ( IPCMP((*it)->addr.addr, addr) )
            {
                gone.push_back(*it);
                it = confirmQueue.erase(it);
            }
            else
                it++;
        }
        SDL_UnlockMutex(confirmQueueMutex);
    }

    for (SendingData *dta : gone)
        delete dta;
}

void ZNDNet::Confirm_Clear()
{
    SendingList gone;

    if ( SDL_LockMutex(confirmQueueMutex) == 0 )
    {
        gone.swap(confirmQueue);
        SDL_UnlockMutex(confirmQueueMutex);
    }

    for (SendingData *dta : gone)
        delete dta;
}

void ZNDNet::Pending_Clear(const NetAddr &addr)
{
    for (PartedList::iterator it = pendingPkt.begin(); it != pendingPkt.end();)
    {
        InPartedPkt *pkt = *it;
        if ( IPCMP(pkt->ipseq.addr, addr) )
        {
            it = pendingPkt.erase(it);
            delete pkt;
        }
        else
            it++;
    }
}

// Bounds: a message larger than any game message, or with no size, is refused. From one address at most
// ZNDNET_MAX_PENDING_ADDR messages, together at most ZNDNET_MAX_PENDING_ADDR_BYTES, are assembled at once: a new one
// past either pushes that address's oldest out (a sender cannot fill the list for everybody, and its own lost pieces
// make room for its next messages). From everyone together ZNDNET_MAX_PENDING and ZNDNET_MAX_PENDING_BYTES: past
// those a new message is refused. PendingCheck() expires what stops arriving (TIMEOUT_PENDING).
InPartedPkt *ZNDNet::Pending_Feed(InRawPkt *pkt)
{
    AddrSeq ipseq(pkt->addr, pkt->hdr.seqid);

    InPartedPkt *parted = NULL;
    for (PartedList::iterator it = pendingPkt.begin(); it != pendingPkt.end(); it++)
    {
        if ((*it)->ipseq == ipseq)
        {
            parted = *it;
            break;
        }
    }

    if (!parted)
    {
        if ( pkt->hdr.fsize == 0 || pkt->hdr.fsize > ZNDNET_MAX_ASSEMBLY )
        {
            rxDropped++;
            delete pkt;
            return NULL;
        }

        for (;;)
        {
            size_t mine = 0, mineBytes = 0, allBytes = 0;
            PartedList::iterator oldest = pendingPkt.end();
            for (PartedList::iterator it = pendingPkt.begin(); it != pendingPkt.end(); it++)
            {
                allBytes += (*it)->len;
                if ( IPCMP((*it)->ipseq.addr, pkt->addr) )
                {
                    mine++;
                    mineBytes += (*it)->len;
                    if ( oldest == pendingPkt.end() )
                        oldest = it;   // (the list is in arrival order)
                }
            }
            if ( oldest != pendingPkt.end() &&
                 (mine >= ZNDNET_MAX_PENDING_ADDR || mineBytes + pkt->hdr.fsize > ZNDNET_MAX_PENDING_ADDR_BYTES) )
            {
                rxDropped++;
                delete *oldest;
                pendingPkt.erase(oldest);
                continue;
            }
            if ( pendingPkt.size() >= ZNDNET_MAX_PENDING || allBytes + pkt->hdr.fsize > ZNDNET_MAX_PENDING_BYTES )
            {
                rxDropped++;
                delete pkt;
                return NULL;
            }
            break;
        }

        parted = new InPartedPkt(ipseq, pkt->hdr.fsize, pkt->hdr.flags, pkt->hdr.uchnl);
        pendingPkt.push_back(parted);
    }

    if ( parted->Feed(pkt, ttime.GetTicks()) ) // Is complete?
    {
        pendingPkt.remove(parted);
        return parted;
    }
    return NULL;
}

void ZNDNet::Pending_Clear()
{
    for (PartedList::iterator it = pendingPkt.begin(); it != pendingPkt.end(); it = pendingPkt.erase(it))
        delete *it;
}




RefData *ZNDNet::USRDataGenData(uint64_t from, bool cast, uint64_t to, void *data, uint32_t sz)
{
    if (!data || !sz)
        return NULL;

    RefDataWStream *rfdat = RefDataWStream::create(32 + sz);
    rfdat->writeU8(USR_MSG_DATA);
    rfdat->writeU64(from);
    rfdat->writeU8(cast ? 1 : 0);
    rfdat->writeU64(to);
    rfdat->writeU32(sz);
    rfdat->write(data, sz);
    return rfdat;
}

void ZNDNet::RendezvousSend()
{
    std::vector<Rendezvous::Out> out;
    rendezvous.Due(ttime.GetTicks(), &out);
    for ( Rendezvous::Out &o : out )
    {
        UDPpacket pkt;
        pkt.channel = -1;
        pkt.data = o.bytes;
        pkt.len = o.len;
        pkt.maxlen = o.len;
        pkt.status = 0;
        const NetAddr to = o.six.Is6() ? o.six : NetAddr::V4(o.ip, o.port);
        NoteSendResult(o.six.Is6() ? sock6.Send(&pkt, o.six, o.local) : SockSend(&pkt, to), to);
    }
}

int ZNDNet::SockSend(UDPpacket *pkt, const NetAddr &to)
{
    if ( !to.Valid() )
        return 0;
#ifdef UA_TEST_HOOKS
    const uint32_t d = sysToken ? (uint32_t)testSendDelayMs : 0;   // (a guest's link turns slow once it has joined)
    if ( d )
    {
        if ( SDL_LockMutex(pinMutex) == 0 )
        {
            if ( delayed.size() < 4096 )
                delayed.push_back(Delayed{ttime.GetTicks() + d, to, std::vector<uint8_t>(pkt->data, pkt->data + pkt->len)});
            SDL_UnlockMutex(pinMutex);
        }
        SockFlushDelayed();
        return 1;
    }
#endif
    return SockSendNow(pkt, to);
}

int ZNDNet::SockSendNow(UDPpacket *pkt, const NetAddr &to)
{
    if ( to.Is6() )
        return sock6.Send(pkt, to, PinFind(to));   // (not open: 0, a failed send)
    if ( !to.Is4() )
        return 0;
    pkt->address = ToIPaddress(to);
    if ( sockIo.Attached() )
        return sockIo.Send(pkt, PinFind(to).V4NetHost());
    return SDLNet_UDP_Send(sock, -1, pkt);
}

#ifdef UA_TEST_HOOKS
void ZNDNet::SockFlushDelayed(bool all)
{
    std::vector<Delayed> due;
    if ( SDL_LockMutex(pinMutex) == 0 )
    {
        const uint64_t now = ttime.GetTicks();
        while ( !delayed.empty() && (all || delayed.front().due <= now) )
        {
            due.push_back(delayed.front());
            delayed.pop_front();
        }
        SDL_UnlockMutex(pinMutex);
    }
    for ( Delayed &d : due )
    {
        UDPpacket p;
        p.channel = -1;
        p.data = d.bytes.data();
        p.len = (int)d.bytes.size();
        p.maxlen = p.len;
        p.status = 0;
        SockSendNow(&p, d.to);
    }
}
#endif

void ZNDNet::PinNote(const NetAddr &addr, const NetAddr &local, bool joined)
{
    if ( addr.Is6() ? !sock6.Opened() : !sockIo.Attached() )
        return;
    if ( SDL_LockMutex(pinMutex) == 0 )
    {
        pins.Note(addr, local, ttime.GetTicks(), joined);
        SDL_UnlockMutex(pinMutex);
    }
}

void ZNDNet::PinRelease(const NetAddr &addr)
{
    if ( SDL_LockMutex(pinMutex) == 0 )
    {
        pins.Release(addr);
        SDL_UnlockMutex(pinMutex);
    }
}

NetAddr ZNDNet::PinFind(const NetAddr &addr)
{
    NetAddr l;
    if ( SDL_LockMutex(pinMutex) == 0 )
    {
        l = pins.Find(addr);
        SDL_UnlockMutex(pinMutex);
    }
    return l;
}

std::atomic<ZNDNet::ForeignTapFn> ZNDNet::foreignTap{nullptr};

bool ZNDNet::ForeignTake(const NetAddr &from, const UDPpacket *p)
{
    const ForeignTapFn fn = foreignTap;
    if ( !fn || !from.Is4() || !p->data || p->len < 4 || p->data[0] != 0x55 )
        return false;
    uint8_t answer[128];
    size_t n = 0;
    if ( !fn(from.V4Number(), from.Port(), p->data, (size_t)p->len, answer, &n) )
        return false;
    if ( n > 0 && n <= sizeof(answer) && n <= (size_t)p->len )
    {
        UDPpacket out;
        out.channel = -1;
        out.data = answer;
        out.len = (int)n;
        out.maxlen = (int)n;
        out.status = 0;
        SockSendNow(&out, from);   // (not counted with the transport's own sends: an answer that fails changes nothing here)
    }
    return true;
}

bool ZNDNet::OutsideSource(const NetAddr &a) const
{
    if ( a.Is6() )
    {
        // IPv6 home: loopback, link-local, unique-local, or one of the host's own /64s (test builds: loopback outside)
        if ( loopbackOutside && Addr6::Loopback(a.ip) )
            return true;
        if ( Addr6::HomeSource(a.ip) )
            return false;
        const uint64_t net = RateKey64(a);
        for ( uint64_t h : homeNets6 )
            if ( h == net )
                return false;
        return true;
    }
    const uint32_t src = a.V4Number();   // the joiner's source address as the host sees it
    return !Secure::HomeSource(src) || (loopbackOutside && (src >> 24) == 127);
}

// The update thread owns shutdown once started. A partial start has to do that work here.
bool ZNDNet::StartThreads(SDL_ThreadFunction receive, SDL_ThreadFunction send, SDL_ThreadFunction update)
{
    threadsEnd = false;
    recvThread = SDL_CreateThread(receive, "", this);
    sendThread = recvThread ? SDL_CreateThread(send, "", this) : nullptr;
    updateThread = sendThread ? SDL_CreateThread(update, "", this) : nullptr;
    if ( updateThread )
        return true;

    threadsEnd = true;
    if ( recvThread )
        SDL_WaitThread(recvThread, nullptr);
    if ( sendThread )
        SDL_WaitThread(sendThread, nullptr);
    recvThread = sendThread = nullptr;
    Send_Clear();
    Recv_Clear();
    sockIo.Detach();   // (before its socket is closed)
    SDLNet_UDP_Close(sock);
    sock = nullptr;
    sock6.Close();
    return false;
}

void ZNDNet::Stop()
{
    if (updateThread)
    {
        threadsEnd = true;
        SDL_WaitThread(updateThread, NULL);
        updateThread = NULL;
    }
}


// token (a client to its host): PKT_FLAG_TOKEN and the token after the channel byte; every later field moves on by it
uint8_t ZNDNet::PrepareOutPacket(SendingData &data, UDPpacket &out, uint64_t token)
{
    const uint32_t maxsz = PktMax(data.addr.addr);   // (IPv4: ZNDNET_PKT_MAXSZ as always)
    if (data.flags & PKT_FLAG_SYSTEM)
    {
        if ( data.pdata->size() <= (maxsz - HDR_OFF_SYS_DATA) )
        {
            out.len = data.pdata->size() + HDR_OFF_SYS_DATA;
            out.maxlen = out.len;
            out.data[HDR_OFF_FLAGS] = PKT_FLAG_SYSTEM;
            data.pdata->copy(&out.data[HDR_OFF_SYS_DATA]);
            return 1;
        }
    }
    else
    {
        const uint32_t tk = token ? HDR_TOKEN_SZ : 0;
        const uint8_t tflag = token ? PKT_FLAG_TOKEN : 0;

        if ( data.pdata->size() <= (maxsz - HDR_OFF_DATA - tk) ) //Normal MSG by one piece
        {
            out.len = data.pdata->size() + HDR_OFF_DATA + tk;
            out.maxlen = out.len;

            out.data[HDR_OFF_FLAGS] = (data.flags & (PKT_FLAG_GARANT | PKT_FLAG_ASYNC)) | tflag;
            writeU32(data.addr.seq, &out.data[HDR_OFF_SEQID]);
            out.data[HDR_OFF_CHANNEL] = data.uchnl;
            if (tk)
                memcpy(&out.data[HDR_OFF_CHANNEL + 1], &token, HDR_TOKEN_SZ);

            data.pdata->copy(&out.data[HDR_OFF_DATA + tk]);
            return 1;
        }
        else if ( data.sended < data.pdata->size() ) // Multipart
        {
            uint32_t UpTo = data.pdata->size();

            if (data.retryUpTo)
                UpTo = data.retryUpTo; //Set upper border, if some part not receieved

            uint32_t pktdatalen = UpTo - data.sended;  //How many bytes we needed to send

            if ( pktdatalen > (maxsz - HDR_OFF_PART_DATA - tk) )
                pktdatalen = (maxsz - HDR_OFF_PART_DATA - tk); //Maximum size we can handle by 1 packet

            out.len = HDR_OFF_PART_DATA + tk + pktdatalen;
            out.maxlen = out.len;

            out.data[HDR_OFF_FLAGS] = PKT_FLAG_PART | (data.flags & (PKT_FLAG_GARANT | PKT_FLAG_ASYNC)) | tflag;
            writeU32(data.addr.seq, &out.data[HDR_OFF_SEQID]);
            out.data[HDR_OFF_CHANNEL] = data.uchnl;
            if (tk)
                memcpy(&out.data[HDR_OFF_CHANNEL + 1], &token, HDR_TOKEN_SZ);

            writeU32(data.pdata->size(), &out.data[HDR_OFF_PART_FSIZE + tk]);
            writeU32(data.sended, &out.data[HDR_OFF_PART_OFFSET + tk]);

            data.pdata->copy(&out.data[HDR_OFF_PART_DATA + tk], data.sended, pktdatalen);

            data.sended += pktdatalen;

            if (data.sended >= UpTo)
                return 1;
            else
                return 2;
        }
    }
    return 0;
}


void ZNDNet::SrvSendConnected(NetUser *usr, bool multisession)
{
    if (!usr)
        return;

    RefDataWStream *strm = RefDataWStream::create();

    strm->writeU8(SYS_MSG_CONNECTED);
    strm->writeU8( multisession ? 1 : 0 ); //has lobby
    strm->writeU64(usr->ID);
    strm->writeSzStr(usr->name);
    strm->writeU64(usr->token);   // this connection's session token: its later packets carry it

    Send_PushData( new SendingData(usr->addr, 0, strm, PKT_FLAG_SYSTEM) );
}

void ZNDNet::SrvSendConnErrIdent(const NetAddr &addr)
{
    RefDataWStream *strm = RefDataWStream::create(4 + joinIdent.size());
    strm->writeU8(SYS_MSG_CONNERR);
    strm->writeU8(ERR_CONN_VERSION);
    const size_t n = joinIdent.size() > 255 ? 255 : joinIdent.size();
    strm->writeU8(n);
    strm->writeStr(joinIdent.substr(0, n));

    Send_PushData( new SendingData(addr, 0, strm, PKT_FLAG_SYSTEM) );
}

void ZNDNet::NoteSendResult(int sent, const NetAddr &to)
{
    const bool six = to.Is6();
    if ( sent > 0 )
    {
        if ( !six )
            sendsDone4++;
        return;
    }
    const int err = SockErrorNow();
    sendFailures++;
    if ( six )
    {
        lastSendErr6 = err;
        sendFailures6++;
    }
    else
    {
        lastSendErrno = err;
        sendFailures4++;
    }
}

bool ZNDNet::SendsRefused() const
{
    return JoinSendsRefused(sendFailures4, sendsDone4, sendFailures6);
}

std::string ZNDNet::SendRefusalText() const
{
    return SockErrorText(sendFailures4 > 0 ? (int)lastSendErrno : (int)lastSendErr6);
}

void ZNDNet::SrvSendConnErr(const NetAddr &addr, uint8_t type)
{
    RefDataWStream *strm = RefDataWStream::create(4);
    strm->writeU8(SYS_MSG_CONNERR);
    strm->writeU8(type);

    Send_PushData( new SendingData(addr, 0, strm, PKT_FLAG_SYSTEM) );
}

RefData *ZNDNet::SrvDataGenUserJoin(NetUser *usr)
{
    if (!usr)
        return NULL;

    RefDataWStream *dat = RefDataWStream::create();
    dat->writeU8(USR_MSG_SES_USERJOIN);
    dat->writeU64(usr->ID);
    dat->writeSzStr(usr->name);
    return dat;
}

void ZNDNet::SrvSendSessionJoin(NetUser *usr, NetSession *ses, bool leader)
{
    if (!usr || !ses)
        return;

    RefDataWStream *dat = RefDataWStream::create();
    dat->writeU8(SYS_MSG_SES_JOIN);
    dat->writeU8(leader ? 1 : 0);
    dat->writeU64(ses->ID);
    dat->writeSzStr(ses->name);
    // the session leader's (the host's) user id, so a joiner knows its host from the join itself, before (and
    // without) the member list; earlier clients stop reading before it
    dat->writeU64(ses->lead ? (uint64_t)ses->lead->ID : 0);

    SendingData *dta = new SendingData(usr->addr, usr->GetSeq(), dat, PKT_FLAG_SYSTEM); // Send, NOW YOU A LEADER!
    dta->SetChannel(usr->__idx, 0);
    Send_PushData(dta);
}

RefData *ZNDNet::SrvDataGenUserList(NetSession *ses)
{
    if (!ses || ses->lobby)
        return NULL;

    RefDataWStream *dat = RefDataWStream::create();
    dat->writeU8(USR_MSG_SES_USERLIST);
    dat->writeU32(ses->users.size());

    for(NetUserList::iterator it = ses->users.begin(); it != ses->users.end(); it++)
    {
        dat->writeU64( (*it)->ID );
        dat->writeSzStr( (*it)->name );
    }

    return dat;
}

void ZNDNet::SrvSendPing(NetUser *usr)
{
    if (!usr)
        return;

    RefDataWStream *strm = RefDataWStream::create();

    strm->writeU8(SYS_MSG_PING);
    strm->writeU32(usr->pingSeq);

    Send_PushData( new SendingData(usr->addr, 0, strm, PKT_FLAG_SYSTEM) );
}

void ZNDNet::SrvSendDisconnectTo(const NetAddr &addr, uint8_t reason, uint64_t id)
{
    RefDataWStream *strm = RefDataWStream::create(12);
    strm->writeU8(SYS_MSG_DISCONNECT);
    strm->writeU8(reason);
    strm->writeU64(id);   // the connection it is meant for (a client with another id ignores it)
    Send_PushData( new SendingData(addr, 0, strm, PKT_FLAG_SYSTEM) );
}

void ZNDNet::SrvSendDisconnect(NetUser *usr, uint8_t reason)
{
    if (!usr)
        return;

    // with a reason (nonzero): the reason and the recipient's connection id follow, and three copies (the packet is not
    // guaranteed and nothing follows it; the host also retries it, src/netlib/single.cpp Reasoned); without one exactly
    // the packet older versions send
    for ( int copy = 0; copy < (reason ? 3 : 1); copy++ )
    {
        RefDataWStream *strm = RefDataWStream::create(12);

        strm->writeU8(SYS_MSG_DISCONNECT);
        if ( reason )
        {
            strm->writeU8(reason);
            strm->writeU64(usr->ID);
        }

        Send_PushData( new SendingData(usr->addr, 0, strm, PKT_FLAG_SYSTEM) );
    }
}

RefData *ZNDNet::SrvDataGenUserLeave(NetUser *usr, uint8_t type)
{
    if (!usr)
        return NULL;

    RefDataWStream *dat = RefDataWStream::create(16);
    dat->writeU8(USR_MSG_SES_USERLEAVE);
    dat->writeU64(usr->ID);
    dat->writeU8(type);
    return dat;
}

void ZNDNet::SrvSessionBroadcast(NetSession *ses, RefData *dat, uint8_t flags, uint8_t chnl, NetUser *from)
{
    if (!dat)
        return;

    bool queued = false;
    if (ses && SDL_LockMutex(sendPktListMutex) == 0)
    {
        for(NetUserList::iterator it = ses->users.begin(); it != ses->users.end(); it++)
        {
            NetUser *usr = *it;
            if (usr && usr != from && usr->net && usr->IsOnline())
            {
                SendingData *dta = new SendingData(usr->addr, usr->GetSeq(), dat, flags);
                dta->SetChannel(usr->__idx, chnl);
                sendPktList.push_back(dta);
                queued = true;
            }
        }
        SDL_UnlockMutex(sendPktListMutex);
    }
    if ( !queued )
        delete dat;   // no recipient took ownership (e.g. the last guest left)
}

bool ZNDNet::SessionCheckName(const std::string &name)
{
    if (name.size() > SES_NAME_MAX)
        return false;

    std::regex re("[[:alnum:]][[:print:]]+[[:graph:]]" );

    if ( std::regex_match (name,  re) )
        return true;

    return false;
}

bool ZNDNet::SessionCheckPswd(const std::string &pswd)
{
    std::regex re("[[:graph:]]{4,16}");

    if ( std::regex_match (pswd,  re) )
        return true;

    return false;
}




void ZNDNet::Recv_PushInRaw(InRawPkt *inpkt)
{
    if (SDL_LockMutex(recvPktListMutex) == 0)
    {
        if ( recvPktList.size() >= ZNDNET_MAX_RAWQ )
        {
            rxDropped++;
            delete inpkt;
        }
        else
            recvPktList.push_back(inpkt);
        SDL_UnlockMutex(recvPktListMutex);
    }
}


InRawPkt *ZNDNet::Recv_PopInRaw()
{
    InRawPkt *ret = NULL;

    if (SDL_LockMutex(recvPktListMutex) == 0)
    {
        if (!recvPktList.empty())
        {
            ret = recvPktList.front();
            recvPktList.pop_front();
        }

        SDL_UnlockMutex(recvPktListMutex);
    }

    return ret;
}

void ZNDNet::Send_PushData(SendingData *data)
{
    if (!data)
        return;

    if (SDL_LockMutex(sendPktListMutex) == 0)
    {
        sendPktList.push_back(data);
        SDL_UnlockMutex(sendPktListMutex);
    }
    else
        delete data;
}

void ZNDNet::Send_RetryData(SendingData *data, size_t from, size_t to, bool decr)
{
    if (!data)
        return;

    if (decr)
    {
        if (data->tr_cnt > 0)
            data->tr_cnt--;
    }


    if (from >= data->pdata->size() || to > data->pdata->size() || (to != 0 && to < from) )
    {
        delete data;
        return;
    }

    data->sended = from;
    data->retryUpTo = to;

    Send_PushData(data);
}




// The send thread's own list (sendWork) is walked and changed only with sendModifyMutex held; new data comes in through
// sendPktList under sendPktListMutex and is moved over by Send_TakeNew. Lock order: sendModifyMutex, then
// sendPktListMutex or confirmQueueMutex (never the other way round, never both of the last two).
SendingList::iterator ZNDNet::Send_TakeNew()
{
    SendingList::iterator first = sendWork.end();

    if (SDL_LockMutex(sendPktListMutex) == 0)
    {
        if (!sendPktList.empty())
        {
            first = sendPktList.begin();   // stays valid: splice moves the nodes themselves
            sendWork.splice(sendWork.end(), sendPktList);
        }
        SDL_UnlockMutex(sendPktListMutex);
    }

    return first;
}

void ZNDNet::Send_Clear(const NetAddr &addr)
{
    if (SDL_LockMutex(sendModifyMutex) == 0)
    {
        Send_TakeNew();

        for (SendingList::iterator it = sendWork.begin(); it != sendWork.end(); )
        {
            SendingData* dta = (*it);
            if ( IPCMP(dta->addr.addr, addr) )
            {
                delete dta;
                it = sendWork.erase(it);
            }
            else
                it++;
        }

        SDL_UnlockMutex(sendModifyMutex);
    }
}

void ZNDNet::Send_Clear()
{
    if (SDL_LockMutex(sendModifyMutex) == 0)
    {
        Send_TakeNew();

        for (SendingList::iterator it = sendWork.begin(); it != sendWork.end(); it = sendWork.erase(it))
            delete *it;

        SDL_UnlockMutex(sendModifyMutex);
    }
}

void ZNDNet::Recv_Clear()
{
    // every raw packet still queued (a burst can leave many after the threads end), freed after the lock is let go
    InRawList gone;
    if (SDL_LockMutex(recvPktListMutex) == 0)
    {
        gone.swap(recvPktList);
        SDL_UnlockMutex(recvPktListMutex);
    }

    for (InRawPkt *p : gone)
        delete p;
}



}
