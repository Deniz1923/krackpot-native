#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include "Kangaroo.h"
#include "Timer.h"
#include "Constants.h"

void printUsage() {
    printf("Kangaroo [-t nbThread] [-d dpBit] [-g g1x,g1y] [-c config] [-w work] [-o out] [-ws period]\n");
    printf("         [-i workfile] [-wi interval] [-m maxStep]\n");
    printf("         [gpu]\n");
    printf(" -t: threads (default 1)\n");
    printf(" -c: config file\n");
    printf(" -w: work file\n");
    printf(" -ws: save work period (seconds)\n");
    printf(" -o: output file\n");
    printf(" -d: DP bit size\n");
    printf(" -g: GPU grid size (e.g., 1x1)\n");
    exit(0);
}

int main(int argc, char* argv[]) {
    int t = 1;
    int d = 0;
    char* configFile = NULL;
    char* workFile = NULL;
    char* outputFile = NULL;
    int ws = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printUsage();
        } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            t = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            configFile = argv[++i];
        } else if (strcmp(argv[i], "-w") == 0 && i + 1 < argc) {
            workFile = argv[++i];
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            outputFile = argv[++i];
        } else if (strcmp(argv[i], "-ws") == 0 && i + 1 < argc) {
            ws = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-d") == 0 && i + 1 < argc) {
            d = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-g") == 0 && i + 1 < argc) {
            // grid size parsed but stubbed for now
            i++;
        }
    }

    Kangaroo k;
    k.SetWorkFile(workFile ? workFile : "");
    if (configFile) {
        k.ParseConfigFile(configFile);
    }
    k.InitRange();
    k.CreateJumpTable();

    // Synthetic quick run
    printf("Kangaroo native started (offline, no network)\n");
    printf("Threads: %d, Config: %s, Work: %s\n", t, configFile ? configFile : "none", workFile ? workFile : "none");

    if (workFile) {
        k.SaveWork(workFile);
    }

    return 0;
}
