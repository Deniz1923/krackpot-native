#include "coordinator.h"

#include <inttypes.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <time.h>

#include "hash_cpu.h"
#include "progress.h"
#include "chunk_order.h"
#include "schedule.h"
#include "secp256k1_cpu.h"

static coordinator_t *g_coord = NULL;

static void signal_handler(int sig) {
    if (g_coord) {
        coordinator_stop(g_coord);
    }
    (void)sig;
}

static void on_progress(uint64_t total_checked, __uint128_t cumulative, double rate,
                        uint32_t dispatch_keys, const char *chunk_start_hex,
                        uint64_t chunk_span, void *user_data) {
    (void)chunk_span;
    (void)user_data;
    (void)cumulative;
    (void)dispatch_keys;

    char rate_str[32];
    if (rate >= 1e9) {
        snprintf(rate_str, sizeof(rate_str), "%.2f G", rate / 1e9);
    } else if (rate >= 1e6) {
        snprintf(rate_str, sizeof(rate_str), "%.2f M", rate / 1e6);
    } else if (rate >= 1e3) {
        snprintf(rate_str, sizeof(rate_str), "%.2f K", rate / 1e3);
    } else {
        snprintf(rate_str, sizeof(rate_str), "%.0f", rate);
    }

    char total_str[32];
    if (total_checked >= 1000000000000ull) {
        snprintf(total_str, sizeof(total_str), "%.2f T", total_checked / 1e12);
    } else if (total_checked >= 1000000000ull) {
        snprintf(total_str, sizeof(total_str), "%.2f B", total_checked / 1e9);
    } else if (total_checked >= 1000000ull) {
        snprintf(total_str, sizeof(total_str), "%.2f M", total_checked / 1e6);
    } else if (total_checked >= 1000ull) {
        snprintf(total_str, sizeof(total_str), "%.2f K", total_checked / 1e3);
    } else {
        snprintf(total_str, sizeof(total_str), "%" PRIu64, total_checked);
    }

    const char *key=chunk_start_hex;
    while(key[0]=='0' && key[1])key++;
    char line[160];
    snprintf(line,sizeof(line),"Session: %s keys | %s keys/s | Key: 0x%s",total_str,rate_str,key);
    if(isatty(STDOUT_FILENO)){
        struct winsize size={0};
        if(ioctl(STDOUT_FILENO,TIOCGWINSZ,&size)==0 && size.ws_col>1 && size.ws_col<sizeof(line))
            line[size.ws_col-1]=0;
        printf("\r\033[2K%s",line);
    }else{
        static double last_log=0;
        struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);
        double seconds=(double)now.tv_sec+now.tv_nsec/1e9;
        if(last_log && seconds-last_log<5)return;
        last_log=seconds;printf("%s\n",line);
    }
    fflush(stdout);
}

static void on_hit(const uint8_t privkey[32], const char *address,
                   int verified, void *user_data) {
    (void)user_data;

    char wif[64];
    if (base58check_wif(privkey, wif, sizeof(wif)) != 0) {
        strcpy(wif, "(encoding failed)");
    }

    printf("\n\n========================================\n");
    printf("*** PUZZLE 71 SOLVED ***\n");
    printf("========================================\n");
    printf("Address: %s\n", address);
    printf("Private key: 0x");
    for (int i = 0; i < 32; i++) printf("%02x", privkey[i]);
    printf("\n");
    printf("WIF: %s\n", wif);
    printf("Verified: %s\n", verified ? "YES" : "NO");
    printf("========================================\n");

    FILE *f = fopen("solution.txt", "w");
    if (f) {
        fprintf(f, "Private key: 0x");
        for (int i = 0; i < 32; i++) fprintf(f, "%02x", privkey[i]);
        fprintf(f, "\nWIF: %s\nAddress: %s\n", wif, address);
        fclose(f);
        printf("Solution saved to solution.txt\n");
    }
}

static void on_device_lost(bool recovering, const char *reason,
                           uint32_t attempt, uint32_t of, void *user_data) {
    (void)user_data;
    if (recovering) {
        printf("\n[Device lost] Recovering... attempt %u/%u (%s)\n",
               attempt, of, reason);
    } else {
        printf("\n[Device lost] Failed to recover: %s\n", reason);
    }
}

static void print_usage(const char *prog) {
    printf("Krackpot Native - Bitcoin Puzzle 71 GPU Solver\n");
    printf("Usage: %s [options]\n", prog);
    printf("Options:\n");
    printf("  -d, --device <id>   GPU device ID (default: 0)\n");
    printf("      --selftest-cpu  Run CPU field/hash/EC known-answer tests\n");
    printf("      --selftest      Run CPU tests plus synthetic GPU pipeline tests\n");
    printf("      --range-start HEX  First key (inclusive, inside Puzzle 71)\n");
    printf("      --range-end HEX    Last key (inclusive)\n");
    printf("      --exclude FILE     Local inclusive HEX_START HEX_END intervals\n");
    printf("      --progress FILE    Resume cursor (default search-progress.dat)\n");
    printf("      --import-progress FILE  Import saved no-exclusion progress, then exit (CPU only)\n");
    printf("      --count-progress FILE   Include validated full-range work inside exclusions in totals\n");
    printf("      --shuffle          Traverse seeded 2^32-key chunks without replacement\n");
    printf("      --sequential       Traverse ascending keys, retaining shuffled history (default)\n");
    printf("      --benchmark SEC    Synthetic GPU benchmark (0<SEC<=30), no search cursor changes\n");
    printf("      --benchmark-keys N  Keys per synthetic dispatch (default 4194304)\n");
    printf("      --plan             Validate range/exclusions without GPU initialization\n");
    printf("  -h, --help          Show this help\n");
    printf("\n");
    printf("Target address: 1PWo3JeB9jrGwfHDNpdGK54CRas7fsVzXU\n");
    printf("Range: 0x400000000000000000 - 0x7FFFFFFFFFFFFFFFFF (2^70 keys)\n");
    printf("\n");
    printf("Press Ctrl+C to stop gracefully.\n");
}

int main(int argc, char *argv[]) {
    int device_id = 0;
    int selftest_cpu = 0;
    int selftest_gpu = 0,plan_only=0;
    double benchmark_seconds=0;
    uint32_t benchmark_keys=1u<<22;int benchmark_keys_set=0;
    __uint128_t range_start=(__uint128_t)1<<70,range_end=((__uint128_t)1<<71)-1;
    const char* exclude_path=NULL;const char* progress_path="search-progress.dat";
    const char* import_path=NULL;
    const char* count_path=NULL;
    int shuffled=0,order_selected=0;

    for (int i = 1; i < argc; i++) {
        if(strcmp(argv[i],"--benchmark-keys")==0){
            if(i+1>=argc){fprintf(stderr,"Missing benchmark key count\n");return 1;}
            const char *value=argv[++i];char *end=NULL;errno=0;unsigned long long n=strtoull(value,&end,10);
            if(errno || !value[0] || *end || n<1 || n>MAX_KEYS_PER_DISPATCH){fprintf(stderr,"Invalid benchmark key count\n");return 1;}
            benchmark_keys=(uint32_t)n;benchmark_keys_set=1;continue;
        }
        if(strcmp(argv[i],"--shuffle")==0 || strcmp(argv[i],"--sequential")==0){
            if(order_selected){fprintf(stderr,"Choose only one search order\n");return 1;}
            shuffled=strcmp(argv[i],"--shuffle")==0;order_selected=1;continue;
        }
        if(strcmp(argv[i],"--benchmark")==0){
            if(i+1>=argc){fprintf(stderr,"Missing benchmark duration\n");return 1;}
            char* end=NULL;errno=0;const char* value=argv[++i];benchmark_seconds=strtod(value,&end);
            if(errno || !value[0] || !end || *end || !isfinite(benchmark_seconds) || benchmark_seconds<=0 || benchmark_seconds>30){fprintf(stderr,"Benchmark seconds must be >0 and <=30\n");return 1;}
            continue;
        }
        if(strcmp(argv[i],"--plan")==0){plan_only=1;continue;}
        if(strcmp(argv[i],"--range-start")==0 || strcmp(argv[i],"--range-end")==0 || strcmp(argv[i],"--exclude")==0 || strcmp(argv[i],"--progress")==0 || strcmp(argv[i],"--import-progress")==0 || strcmp(argv[i],"--count-progress")==0){
            const char* option=argv[i];
            if(i+1>=argc || !argv[i+1][0]){fprintf(stderr,"Missing value for %s\n",option);return 1;}
            const char* value=argv[++i];
            if(strcmp(option,"--exclude")==0)exclude_path=value;
            else if(strcmp(option,"--progress")==0)progress_path=value;
            else if(strcmp(option,"--import-progress")==0)import_path=value;
            else if(strcmp(option,"--count-progress")==0)count_path=value;
            else {
                __uint128_t bound;
                if(coverage_parse_hex(value,&bound)!=0){fprintf(stderr,"Invalid hex range bound\n");return 1;}
                if(strcmp(option,"--range-start")==0)range_start=bound;else range_end=bound;
            }
            continue;
        }
        if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--device") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Error: --device requires an argument\n");
                return 1;
            }
            const char* value=argv[++i];char* end=NULL;errno=0;long parsed=strtol(value,&end,10);
            if(errno || !value[0] || !end || *end || parsed<0 || parsed>INT32_MAX){fprintf(stderr,"Invalid GPU device ID\n");return 1;}
            device_id=(int)parsed;
        } else if (strcmp(argv[i], "--selftest-cpu") == 0) {
            selftest_cpu = 1;
        } else if (strcmp(argv[i], "--selftest") == 0) {
            selftest_gpu = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    if(benchmark_keys_set && !benchmark_seconds){fprintf(stderr,"--benchmark-keys requires --benchmark\n");return 1;}
    if(plan_only && (selftest_cpu || selftest_gpu)){fprintf(stderr,"--plan cannot be combined with self-tests\n");return 1;}
    if(order_selected && (selftest_cpu || selftest_gpu || benchmark_seconds)){
        fprintf(stderr,"Search order cannot be combined with self-tests or benchmarks\n");return 1;
    }
    if(import_path && (selftest_cpu || selftest_gpu || plan_only || benchmark_seconds)){
        fprintf(stderr,"--import-progress cannot be combined with plan, self-tests or benchmarks\n");return 1;
    }
    if(benchmark_seconds && (selftest_cpu || selftest_gpu || plan_only || exclude_path || count_path || strcmp(progress_path,"search-progress.dat") || range_start!=((__uint128_t)1<<70) || range_end!=(((__uint128_t)1<<71)-1))){fprintf(stderr,"Benchmark cannot be combined with search-range or test options\n");return 1;}
    if (selftest_cpu || selftest_gpu) {
        int fails = 0;
        fails += hash_cpu_selftest() != 0;
        fails += secp256k1_cpu_selftest() != 0;
        if (selftest_gpu) fails += coordinator_selftest(device_id) != 0;
        if (fails == 0) {
            printf("\nAll requested self-tests passed.\n");
            return 0;
        }
        fprintf(stderr, "\nSelf-tests failed.\n");
        return 1;
    }

    if(range_start<((__uint128_t)1<<70) || range_end>=((__uint128_t)1<<71) || range_start>range_end){fprintf(stderr,"Range must lie inside Puzzle 71's interval\n");return 1;}
    coverage_t coverage;
    if(coverage_load(&coverage,exclude_path,(__uint128_t)1<<70,((__uint128_t)1<<71)-1)!=0)return 1;
    __uint128_t excluded=0;
    for(size_t i=0;i<coverage.count;i++){
        __uint128_t lo=coverage.ranges[i].start>range_start?coverage.ranges[i].start:range_start;
        __uint128_t hi=coverage.ranges[i].end<range_end?coverage.ranges[i].end:range_end;
        if(lo<=hi)excluded+=hi-lo+1;
    }
    printf("Selected interval: %.0Lf keys; explicitly excluded: %.0Lf; eligible: %.0Lf\n",(long double)(range_end-range_start+1),(long double)excluded,(long double)(range_end-range_start+1-excluded));
    if(coverage.count)fprintf(stderr,"Exclusions are user-supplied claims, not verified scans. Skipped keys will not be checked.\n");
    printf("Search order: %s\n",shuffled?"Shuffled chunks (2^32 keys, saved seed, without replacement)":"Sequential");
    if(plan_only){coverage_free(&coverage);return 0;}
    if(import_path){
        unsigned char policy[32];__uint128_t next=0;
        if(coverage_digest(&coverage,policy)!=0){coverage_free(&coverage);return 1;}
        int imported=progress_import_full(import_path,progress_path,range_start,range_end,policy,&next);
        coverage_free(&coverage);
        if(imported<0)return 1;
        printf("%s; next key: 0x%016" PRIx64 "%016" PRIx64 "\n",
               imported?"Imported saved full-range progress":"Retained existing progress",
               (uint64_t)(next>>64),(uint64_t)next);
        printf("Source checkpoint retained: %s\n",import_path);
        return 0;
    }
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    coordinator_t *coord = NULL;
    if (coordinator_init(&coord, device_id) != 0) {
        fprintf(stderr, "Failed to initialize coordinator\n");
        coverage_free(&coverage);return 1;
    }
    coordinator_configure_search(coord,range_start,range_end,&coverage,progress_path);
    coordinator_configure_order(coord,shuffled!=0);
    coordinator_configure_count_source(coord,count_path);
    g_coord = coord;

    coordinator_set_callbacks(coord, on_progress, on_hit, on_device_lost, NULL);

    printf("Krackpot Native - Bitcoin Puzzle 71 GPU Solver\n");
    printf("===============================================\n");
    printf("Target: 1PWo3JeB9jrGwfHDNpdGK54CRas7fsVzXU\n");
    printf("Range: 0x400000000000000000 - 0x7FFFFFFFFFFFFFFFFF (2^70 keys)\n");
    printf("GPU: %s\n", coordinator_device_name(coord));
    printf("===============================================\n\n");

    int ret = benchmark_seconds ? coordinator_benchmark(coord,benchmark_seconds,benchmark_keys) : coordinator_start(coord);

    coordinator_cleanup(coord);
    coverage_free(&coverage);
    g_coord = NULL;

    return ret;
}
