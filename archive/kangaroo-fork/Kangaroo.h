#ifndef KANGAROO_H
#define KANGAROO_H

#include <string>
#include <vector>
#include "Constants.h"
#include "SECPK1/SECP256k1.h"
#include "HashTable.h"

class Int;
class Point;

class Kangaroo {
public:
    Kangaroo();
    ~Kangaroo();
    bool ParseConfigFile(const char* fileName);
    bool InitRange();
    bool CreateJumpTable();
    bool SolveKeyGPU();
    bool SolveKeyCPU();
    bool CheckKey(Int* pk, char sInfo, int sType);
    bool Output(Int* pk, char sInfo, int sType);
    bool SaveWork(const char* fileName);
    bool LoadWork(const char* fileName);
    bool Process(const char* fileName);
    bool GetConfigFromServer();
    void ConnectToServer();
    void SendToServer();
    void ProcessServer();
    void WaitForServer();
    int GetDPCount() const;
    void SetClientMode(bool mode);
    void SetWorkFile(const char* file);
    std::string GetWorkFile() const;

private:
    SECP256K1* secp;
    HashTable* hashTable;
    bool clientMode;
    std::string serverIp;
    int port;
    std::string workFile;
    bool useSymmetry;
    int nbJump;
    int rangePower;
    std::string rangeStartHex;
    std::string rangeEndHex;
};

#endif
