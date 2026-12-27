// The names of DirectPlay that the engine's headers mention. There is no network play: in
// single player the engine's client and server call each other, see platform/src/net_port.cpp.
#pragma once
#include "windows.h"
#define DPNSEND_NOCOMPLETE 0x0002
#define DPNSEND_GUARANTEED 0x0008
#define DPNSEND_NONSEQUENTIAL 0x0010
#define DPNSEND_PRIORITY_HIGH 0x0080
#define DPNSEND_COALESCE 0x0100
#define DPNSEND_IMMEDIATELLY 0x0200
struct DPN_CONNECTION_INFO {
    DWORD dwSize, dwRoundTripLatencyMS, dwThroughputBPS, dwPeakThroughputBPS, dwBytesSentGuaranteed, dwPacketsSentGuaranteed,
        dwBytesSentNonGuaranteed, dwPacketsSentNonGuaranteed, dwBytesRetried, dwPacketsRetried, dwBytesDropped, dwPacketsDropped,
        dwMessagesTransmittedHighPriority, dwMessagesTimedOutHighPriority, dwMessagesTransmittedNormalPriority,
        dwMessagesTimedOutNormalPriority, dwMessagesTransmittedLowPriority, dwMessagesTimedOutLowPriority, dwBytesReceivedGuaranteed,
        dwPacketsReceivedGuaranteed, dwBytesReceivedNonGuaranteed, dwPacketsReceivedNonGuaranteed, dwMessagesReceived;
};
struct DPN_APPLICATION_DESC { DWORD dwCurrentPlayers, dwMaxPlayers; GUID guidInstance; };
struct IDirectPlay8Address;
struct IDirectPlay8Client;
struct IDirectPlay8Server;
