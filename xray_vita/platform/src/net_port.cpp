// xrNetServer for one machine: what NET_Client.cpp and NET_Server.cpp do in single player
// ("direct connect"), where CLevel and xrServer pass messages to each other. The parts that
// are still needed are the engine's own code; DirectPlay is left out.
#include "engine/xrNetServer/stdafx.h"
#include "engine/xrNetServer/NET_Client.h"
#include "engine/xrNetServer/NET_Server.h"
#include "engine/xrNetServer/NET_Common.h"

// Unlike the original, a waiting message takes the memory of its size, not a NET_Packet of 8 KB: when a level goes there are over a
// thousand, of some bytes each, and 9 MB were more than was left. The order and what the reader gets are the same.
INetQueue::INetQueue() {
    front = xr_new<NET_Packet>();
    front_in = false;
}
INetQueue::~INetQueue() {
    cs.Enter();
    for (u32 it = 0; it < unused.size(); it++) xr_delete(unused[it]);
    for (u32 it = 0; it < ready.size(); it++) xr_free(ready[it]);
    xr_delete(front);
    cs.Leave();
}
NET_Packet* INetQueue::CreateGet() {  // to be filled, then CreateCommit()
    NET_Packet* P = 0;
    cs.Enter();
    if (!unused.empty()) {
        P = unused.back();
        unused.pop_back();
    }
    cs.Leave();
    return P ? P : xr_new<NET_Packet>();
}
void INetQueue::CreateCommit(NET_Packet* P) {
    xr_waiting* W = (xr_waiting*)xr_malloc(offsetof(xr_waiting, data) + P->B.count);
    W->count = P->B.count;
    W->r_pos = P->r_pos;
    W->time = P->timeReceive;
    CopyMemory(W->data, P->B.data, P->B.count);
    cs.Enter();
    ready.push_back(W);
    unused.push_back(P);
    cs.Leave();
}
NET_Packet* INetQueue::Retreive() {  // the first one; the same until Release()
    NET_Packet* P = 0;
    cs.Enter();
    if (!ready.empty()) {
        if (!front_in) {
            const xr_waiting* W = ready.front();
            front->construct(W->data, W->count);
            front->r_pos = W->r_pos;
            front->timeReceive = W->time;
            front_in = true;
        }
        P = front;
    }
    cs.Leave();
    return P;
}
void INetQueue::Release() {
    cs.Enter();
    VERIFY(!ready.empty());
    xr_free(ready.front());
    front_in = false;
    ready.pop_front();
    cs.Leave();
}

XRNETSERVER_API Flags32 psNET_Flags = {0};
XRNETSERVER_API int psNET_ClientUpdate = 30;
XRNETSERVER_API int psNET_ClientPending = 2;
XRNETSERVER_API char psNET_Name[32] = "Player";
XRNETSERVER_API BOOL psNET_direct_connect = FALSE;
XRNETSERVER_API int psNET_ServerUpdate = 30;
XRNETSERVER_API int psNET_ServerPending = 2;
XRNETSERVER_API ClientID BroadcastCID(0xffffffff);

static void no_network(LPCSTR what) { Debug.fatal(DEBUG_INFO, "%s: this port has no network play", what); }

// ---------------------------------------------------------------------------- client
IPureClient::IPureClient(CTimer* timer) : net_Statistic(timer) {
    NET = NULL;
    net_Address_server = NULL;
    net_Address_device = NULL;
    device_timer = timer;
    net_Connected = EnmConnectionWait;
    net_Syncronised = FALSE;
    net_Disconnected = FALSE;
    net_Time_LastUpdate = 0;
    net_TimeDelta = net_TimeDelta_Calculated = net_TimeDelta_User = 0;
}

IPureClient::~IPureClient() { psNET_direct_connect = FALSE; }

BOOL IPureClient::Connect(LPCSTR options) {
    R_ASSERT(options);
    if (!psNET_direct_connect) no_network("IPureClient::Connect");
    net_Disconnected = FALSE;
    net_TimeDelta = 0;
    return TRUE;
}

void IPureClient::Disconnect() {
    net_Connected = EnmConnectionWait;
    net_Syncronised = FALSE;
}

void IPureClient::OnMessage(void* data, u32 size) {
    NET_Packet* P = net_Queue.CreateGet();
    P->construct(data, size);
    P->timeReceive = timeServer_Async();
    u16 type;
    P->r_begin(type);
    net_Queue.CreateCommit(P);
}

BOOL IPureClient::net_HasBandwidth() {
    const u32 now = TimeGlobal(device_timer);
    if (net_Disconnected || !psNET_ClientUpdate) return FALSE;
    const u32 interval = psNET_Flags.test(NETFLAG_MINIMIZEUPDATES) ? 1000 : 1000 / psNET_ClientUpdate;
    if (now - net_Time_LastUpdate <= interval) return FALSE;
    net_Time_LastUpdate = now;
    return TRUE;
}

void IPureClient::timeServer_Correct(u32 sv_time, u32 cl_time) {}  // one clock
void IPureClient::net_Syncronize() { net_Syncronised = TRUE; }
BOOL IPureClient::net_IsSyncronised() { return net_Syncronised; }
void IPureClient::ClearStatistic() { net_Statistic.Clear(); }
void IPureClient::UpdateStatistic() {}
void IPureClient::Send(NET_Packet& P, u32 flags, u32 timeout) { no_network("IPureClient::Send"); }
void IPureClient::SendTo_LL(void*, u32, u32, u32) { no_network("IPureClient::SendTo_LL"); }
void IPureClient::_SendTo_LL(const void*, u32, u32, u32) { no_network("IPureClient::_SendTo_LL"); }
void IPureClient::_Recieve(const void*, u32, u32) { no_network("IPureClient::_Recieve"); }
void IPureClient::Flush_Send_Buffer() {}
bool IPureClient::GetServerAddress(ip_address&, DWORD* port) {
    *port = 0;
    return false;
}

// ---------------------------------------------------------------------------- server
void ip_address::set(LPCSTR src_string)
{
	u32		buff[4];
	int cnt = sscanf(src_string, "%d.%d.%d.%d", &buff[0], &buff[1], &buff[2], &buff[3]);
	if(cnt==4)
	{
		m_data.a1	= u8(buff[0]&0xff);
		m_data.a2	= u8(buff[1]&0xff);
		m_data.a3	= u8(buff[2]&0xff);
		m_data.a4	= u8(buff[3]&0xff);
	}else
	{
		Msg			("! Bad ipAddress format [%s]",src_string);
		m_data.data		= 0;
	}
}

xr_string ip_address::to_string() const
{
	string128	res;
	sprintf_s	(res,sizeof(res),"%d.%d.%d.%d", m_data.a1, m_data.a2, m_data.a3, m_data.a4);
	return		res;
}


IClient::IClient( CTimer* timer )
  : stats(timer),
    server(NULL)
{
	dwTime_LastUpdate	= 0;
	flags.bLocal = FALSE;
	flags.bConnected = FALSE;
	flags.bReconnect = FALSE;
	flags.bVerified = TRUE;
}

IClient::~IClient()
{
}

void IClientStatistic::Update(DPN_CONNECTION_INFO& CI)
{
	u32 time_global		= TimeGlobal(device_timer);
	if (time_global-dwBaseTime >= 999)
	{
		dwBaseTime		= time_global;
		
		mps_recive		= CI.dwMessagesReceived - mps_receive_base;
		mps_receive_base= CI.dwMessagesReceived;

		u32	cur_msend	= CI.dwMessagesTransmittedHighPriority+CI.dwMessagesTransmittedNormalPriority+CI.dwMessagesTransmittedLowPriority;
		mps_send		= cur_msend - mps_send_base;
		mps_send_base	= cur_msend;

		dwBytesPerSec = (dwBytesPerSec*9 + dwBytesSended)/10;
		dwBytesSended = 0;
	}
	ci_last	= CI;
}

void IClient::_SendTo_LL(const void*, u32, u32, u32) { no_network("IClient::_SendTo_LL"); }

IClient*	IPureServer::ID_to_client		(ClientID ID, bool ScanAll)
{
	if ( 0 == ID.value() )			return NULL;
	csPlayers.Enter	();

	for ( u32 client = 0; client < net_Players.size(); ++client )
	{
		if ( net_Players[client]->ID == ID )
		{
			csPlayers.Leave();
			return net_Players[client];
		}
	}
	if ( ScanAll )
	{
		for ( u32 client = 0; client < net_Players_disconnected.size(); ++client )
		{
			if ( net_Players_disconnected[client]->ID == ID )
			{
				csPlayers.Leave();
				return net_Players_disconnected[client];
			}
		}
	};
	csPlayers.Leave();
	return NULL;
}


IPureServer::IPureServer(CTimer* timer, BOOL dedicated) : m_bDedicated(dedicated) {
    device_timer = timer;
    stats.clear();
    SV_Client = NULL;
    NET = NULL;
    net_Address_device = NULL;
    psNET_Port = 0;
}

IPureServer::~IPureServer() {
    SV_Client = NULL;
    psNET_direct_connect = FALSE;
}

IPureServer::EConnect IPureServer::Connect(LPCSTR options) {
    connect_options = options;
    if (!strstr(options, "/single")) no_network("IPureServer::Connect");
    psNET_direct_connect = TRUE;
    return ErrNoError;
}

void IPureServer::Disconnect() {}
void IPureServer::_Recieve(const void*, u32, u32) { no_network("IPureServer::_Recieve"); }
void IPureServer::Flush_Clients_Buffers() {}
void IPureServer::SendTo_LL(ClientID, void*, u32, u32, u32) { no_network("IPureServer::SendTo_LL"); }
void IPureServer::SendTo_Buf(ClientID id, void* data, u32 size, u32 flags, u32 timeout) { SendTo_LL(id, data, size, flags, timeout); }

void	IPureServer::SendTo		(ClientID ID/*DPNID ID*/, NET_Packet& P, u32 dwFlags, u32 dwTimeout)
{
	SendTo_LL( ID, P.B.data, P.B.count, dwFlags, dwTimeout );
}

void	IPureServer::SendBroadcast_LL(ClientID exclude, void* data, u32 size, u32 dwFlags)
{
	csPlayers.Enter();
	
	for( u32 i=0; i<net_Players.size(); i++ )
	{
		IClient* player = net_Players[i];
		
		if( player->ID == exclude )     continue;
		if( !player->flags.bConnected ) continue;
		
		SendTo_LL( player->ID, data, size, dwFlags );
	}
	
	csPlayers.Leave	();
}

void	IPureServer::SendBroadcast(ClientID exclude, NET_Packet& P, u32 dwFlags)
{
	// Perform broadcasting
	SendBroadcast_LL( exclude, P.B.data, P.B.count, dwFlags );
}

u32 IPureServer::OnMessage(NET_Packet&, ClientID) { return 0; }
void IPureServer::OnCL_Connected(IClient* C) { Msg("* Player '%s' connected.", C->name.c_str()); }
void IPureServer::OnCL_Disconnected(IClient* C) { Msg("* Player '%s' disconnected.", C->name.c_str()); }
BOOL IPureServer::HasBandwidth(IClient* C) {
    C->dwTime_LastUpdate = TimeGlobal(device_timer);
    return TRUE;
}
void IPureServer::UpdateClientStatistic(IClient*) {}
void IPureServer::ClearStatistic() { stats.clear(); }

// Kicking and banning belong to internet games.
bool IPureServer::DisconnectClient(IClient*) { return false; }
bool IPureServer::DisconnectClient(IClient*, string512&) { return false; }
bool IPureServer::DisconnectAddress(const ip_address&) { return false; }
bool IPureServer::GetClientAddress(IDirectPlay8Address*, ip_address&, DWORD*) { return false; }
bool IPureServer::GetClientAddress(ClientID, ip_address&, DWORD*) { return false; }
IBannedClient* IPureServer::GetBannedClient(const ip_address&) { return NULL; }
void IPureServer::BanClient(IClient*, u32) {}
void IPureServer::BanAddress(const ip_address&, u32) {}
void IPureServer::UnBanAddress(const ip_address&) {}
void IPureServer::Print_Banned_Addreses() {}
void IPureServer::UpdateBannedList() {}
