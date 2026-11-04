#ifndef NETWORK_H
#define NETWORK_H

class Network {
public:
    static void InitSocket();
    static bool GetConfigFromServer();
    static bool ConnectToServer(void* sock);
    static void SendToServer();
    static bool GetKangaroosFromServer();
};
#endif
