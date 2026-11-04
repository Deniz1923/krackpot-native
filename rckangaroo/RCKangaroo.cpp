// This file is a part of RCKangaroo software
// (c) 2024, RetiredCoder (RC)
// License: GPLv3, see "LICENSE.TXT" file
// https://github.com/RetiredC


#include <iostream>
#include <vector>
#include <atomic>
#include <csignal>
#include <memory>
#include <stdexcept>
#include <sstream>
#include <iomanip>
#include <filesystem>
#include <cmath>
#include <limits>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include "Checkpoint.h"
#include "Collision.h"
#include "ResultFile.h"
#include "DpPolicy.h"

#include "cuda_runtime.h"
#include "cuda.h"

#include "defs.h"
#include "utils.h"
#include "GpuKang.h"


EcJMP EcJumps1[JMP_CNT];
EcJMP EcJumps2[JMP_CNT];
EcJMP EcJumps3[JMP_CNT];

RCGpuKang* GpuKangs[MAX_GPU_CNT];
int GpuCnt;
std::atomic<int> ThrCnt{0};
volatile bool gSolved;

EcInt Int_HalfRange;
EcPoint Pnt_HalfRange;
EcPoint Pnt_NegHalfRange;
EcInt x32;
EcPoint Pntx32;
Ec ec;

CriticalSection csAddPoints;
u8* pPntList;
u8* pPntList2;
volatile int PntIndex;
TFastBase db;
EcPoint gPntToSolve;
EcInt gPrivKey;

volatile u64 TotalOps;
u32 TotalSolved;
std::atomic<unsigned> gTotalErrors{0};
__uint128_t PntTotalOps;
bool IsBench;

u32 gDP;
u32 gRange;
EcInt gStart;
bool gStartSet;
EcPoint gPubKey;
u8 gGPUs_Mask[MAX_GPU_CNT];
char gTamesFileName[1024];
double gMax;
bool gGenMode; //tames generation mode
bool gIsOpsLimit;

std::string gCheckpoint, gResume;
unsigned gSaveSeconds=60;
int gBlocks=1, gDelayMs=20;
bool gTurbo=false, gFatal=false, gDpAuto=false, gPlan=false;
uint64_t gDpMemoryMiB=4096;
uint64_t gElapsed=0;
uint64_t gStatsTime=0,gStatsDps=0;
__uint128_t gStatsOps=0;
volatile sig_atomic_t gStopRequested=0;
static void HandleStop(int) { gStopRequested=1; }
static void Usage() {
 printf("Offline RCKangaroo with complete session checkpoints\n"
 "Required: -gpu N -pubkey HEX -start HEX -range BITS -dp BITS\n"
 "DP: 14..60 for source CUDA; 14..32 for -turbo. Or -dp auto -dp-memory-mib N\n"
 "GPU-free estimate: --plan -range BITS -dp auto -dp-memory-mib N [-blocks N]\n"
 "Optional: -checkpoint FILE -resume FILE -save-seconds N\n"
 "          -blocks N (default 1) -delay-ms N (default 20) -turbo -max N\n"
 "Checkpoint resume requires identical target, GPU selection, blocks and kernel mode.\n"
 "No arguments/help never starts GPU work.\n");
}
static std::string SessionKey() {
 char start[100],x[100],y[100];gStart.GetHexStr(start);gPubKey.x.GetHexStr(x);gPubKey.y.GetHexStr(y);
 return std::string("RCK4-618473acd7f5-v1-le64-step1000-group24-jump512:")+start+":"+x+":"+y+":"+std::to_string(gRange)+":"+std::to_string(gDP);
}
static bool PauseWorkers() {
 for(int i=0;i<GpuCnt;i++) GpuKangs[i]->PauseRequested=true;
 auto deadline=GetTickCount64()+60000;
 for(;;) {
  bool ready=true;
  for(int i=0;i<GpuCnt;i++) {
   if(GpuKangs[i]->Failed || GpuKangs[i]->Finished) return false;
   if(!GpuKangs[i]->Paused) ready=false;
  }
  if(ready)return true;
  if(GetTickCount64()>deadline)return false;
  Sleep(2);
 }
}
static void ResumeWorkers(){
 for(int i=0;i<GpuCnt;i++)GpuKangs[i]->PauseRequested=false;
 for(int i=0;i<GpuCnt;i++)while(GpuKangs[i]->Paused)Sleep(1);
}
static std::string JumpFingerprint() {
 std::ostringstream out;char str[100];
 for(auto* table:{EcJumps1,EcJumps2,EcJumps3})for(int i=0;i<JMP_CNT;i++){table[i].dist.GetHexStr(str);out<<str<<';';}
 return out.str();
}
static void SaveSession(uint64_t elapsed) {
 if(gCheckpoint.empty())return;
 SnapshotWriter w(gCheckpoint);w.text(SessionKey());w.text(JumpFingerprint());
 w.u64(GpuCnt);w.u64(elapsed);
 w.counter(PntTotalOps);
 w.u64(gTotalErrors.load());w.text(SaveRandomState());
 db.SaveSnapshot(w);
 for(int i=0;i<GpuCnt;i++)GpuKangs[i]->SaveSnapshot(w);
 w.finish();printf("Checkpoint saved: %s (%llu DPs)\n",gCheckpoint.c_str(),db.GetBlockCnt());
}
static void LoadSession() {
 // Validate every device before uploading any walk state.
 {
  SnapshotReader scan(gResume);
  if(scan.text(1024)!=SessionKey() || scan.text(120000)!=JumpFingerprint() || scan.u64()!=(uint64_t)GpuCnt)throw std::runtime_error("checkpoint session mismatch");
  scan.u64();scan.counter();if(scan.u64())throw std::runtime_error("checkpoint contains computation errors");scan.text(10000);
  auto count=scan.u64();if(count>1000000000000ULL)throw std::runtime_error("invalid DP count");scan.skip(count*35);
  for(int i=0;i<GpuCnt;i++) {
   auto layout=GpuKangs[i]->Layout();layout.match(scan);
   for(auto size:layout.sizes())scan.skip(size);
  }
  scan.finish();
 }
 SnapshotReader r(gResume);
 if(r.text(1024)!=SessionKey() || r.text(120000)!=JumpFingerprint())throw std::runtime_error("checkpoint target or jump-table mismatch");
 if(r.u64()!=(uint64_t)GpuCnt)throw std::runtime_error("checkpoint GPU count mismatch");
 gElapsed=r.u64();PntTotalOps=r.counter();auto errors=r.u64();if(errors)throw std::runtime_error("checkpoint contains computation errors");
 auto rng=r.text(10000);db.LoadSnapshot(r);
 for(int i=0;i<GpuCnt;i++)GpuKangs[i]->LoadSnapshot(r);
 r.finish();RestoreRandomState(rng);
 printf("Checkpoint loaded: %s (%llu DPs)\n",gResume.c_str(),db.GetBlockCnt());
}

#pragma pack(push, 1)
struct DBRec
{
	u8 x[12];
	u8 d[22];
	u8 type; //0 - tame, 1 - wild1, 2 - wild2
};
#pragma pack(pop)

void InitGpus()
{
	GpuCnt = 0;
	int gcnt = 0;
	cudaGetDeviceCount(&gcnt);
	if (gcnt > MAX_GPU_CNT)
		gcnt = MAX_GPU_CNT;

//	gcnt = 1; //dbg
	if (!gcnt)
		return;

	int drv, rt;
	cudaRuntimeGetVersion(&rt);
	cudaDriverGetVersion(&drv);
	char drvver[100];
	sprintf(drvver, "%d.%d/%d.%d", drv / 1000, (drv % 100) / 10, rt / 1000, (rt % 100) / 10);

	printf("CUDA devices: %d, CUDA driver/runtime: %s\r\n", gcnt, drvver);
	cudaError_t cudaStatus;
	for (int i = 0; i < gcnt; i++)
	{
		cudaStatus = cudaSetDevice(i);
		if (cudaStatus != cudaSuccess)
		{
			printf("cudaSetDevice for gpu %d failed!\r\n", i);
			continue;
		}

		if (!gGPUs_Mask[i])
			continue;

		cudaDeviceProp deviceProp;
		cudaGetDeviceProperties(&deviceProp, i);
		printf("GPU %d: %s, %.2f GB, %d CUs, cap %d.%d, PCI %d, L2 size: %d KB\r\n", i, deviceProp.name, ((float)(deviceProp.totalGlobalMem / (1024 * 1024))) / 1024.0f, deviceProp.multiProcessorCount, deviceProp.major, deviceProp.minor, deviceProp.pciBusID, deviceProp.l2CacheSize / 1024);
		int cm = deviceProp.major * 10 + deviceProp.minor;

		if (deviceProp.major < 6)
		{
			printf("GPU %d - not supported, skip\r\n", i);
			continue;
		}

		cudaSetDeviceFlags(cudaDeviceScheduleBlockingSync);

		GpuKangs[GpuCnt] = new RCGpuKang();
		GpuKangs[GpuCnt]->CudaIndex = i;
		GpuKangs[GpuCnt]->persistingL2CacheMaxSize = deviceProp.persistingL2CacheMaxSize;
		GpuKangs[GpuCnt]->mpCnt = deviceProp.multiProcessorCount;
        GpuKangs[GpuCnt]->ComputeCapability=cm;
		GpuKangs[GpuCnt]->JumperInd = GpuCnt;

		if (!gTurbo || ((cm != 89) && (cm != 120)))
		{
			GpuKangs[GpuCnt]->sm_inv_cnt = 0;
			printf("GPU %d: use 3.x version of RCKangaroo to get better performance!\r\n", i);
		}
		else
		{
			GpuKangs[GpuCnt]->Is5xxx = (deviceProp.major == 12);
			GpuKangs[GpuCnt]->sm_inv_cnt = GpuKangs[GpuCnt]->Is5xxx ? (GpuKangs[GpuCnt]->mpCnt / 24) : (GpuKangs[GpuCnt]->mpCnt / 32);
			if (!GpuKangs[GpuCnt]->sm_inv_cnt)
				GpuKangs[GpuCnt]->sm_inv_cnt = 1;
			printf("GPU %d: turbo kernel is enabled!\r\n", i);
		}
		GpuCnt++;
	}
	printf("Total GPUs for work: %d\r\n", GpuCnt);
}
#ifdef _WIN32
u32 __stdcall kang_thr_proc(void* data)
{
	RCGpuKang* Kang = (RCGpuKang*)data;
	Kang->Execute();
	InterlockedDecrement(&ThrCnt);
	return 0;
}
#else
void* kang_thr_proc(void* data)
{
	RCGpuKang* Kang = (RCGpuKang*)data;
	Kang->Execute();
	--ThrCnt;
	return 0;
}
#endif
void AddPointsToList(u32* data, int pnt_cnt, u32 KangCnt, u64 ops_cnt, int JumperInd)
{
	for (int i = 0; i < pnt_cnt; i++) //convert KangInd to KangType
	{
		u32* p = data + (GPU_DP_SIZE / 4) * i;
		int KangInd = p[10];
		p[10] = (KangInd < KangCnt / 3) ? TAME : WILD;

		//optional: restart kang after DP
		//GpuKangs[JumperInd]->ToRestartKangaroo(KangInd);
	}
	csAddPoints.Enter();
	if (PntIndex + pnt_cnt > MAX_CNT_LIST)
	{
		csAddPoints.Leave();
		printf("DPs buffer overflow; aborting without checkpointing advanced walks!\r\n");
        GpuKangs[JumperInd]->Failed=true;gTotalErrors++;
		return;
	}
	memcpy(pPntList + GPU_DP_SIZE * PntIndex, data, pnt_cnt * GPU_DP_SIZE);
	PntIndex += pnt_cnt;
	if(PntTotalOps+ops_cnt<PntTotalOps){
        GpuKangs[JumperInd]->Failed=true;gTotalErrors++;csAddPoints.Leave();return;
    }
    PntTotalOps += ops_cnt;
	csAddPoints.Leave();
}


void CheckNewPoints()
{
	csAddPoints.Enter();
	if (!PntIndex)
	{
		csAddPoints.Leave();
		return;
	}

	int cnt = PntIndex;
	memcpy(pPntList2, pPntList, GPU_DP_SIZE * cnt);
	PntIndex = 0;
	csAddPoints.Leave();

	for (int i = 0; i < cnt; i++)
	{
		DBRec nrec;
		u8* p = pPntList2 + i * GPU_DP_SIZE;
		memcpy(nrec.x, p, 12);
		memcpy(nrec.d, p + 16, 22);
		nrec.type = gGenMode ? TAME : p[40];

		DBRec* pref = (DBRec*)db.FindOrAddDataBlock((u8*)&nrec);
		if (gGenMode)
			continue;
		if (pref)
		{
			//in db we dont store first 3 bytes so restore them
			DBRec tmp_pref;
			memcpy(&tmp_pref, &nrec, 3);
			memcpy(((u8*)&tmp_pref) + 3, pref, sizeof(DBRec) - 3);
			pref = &tmp_pref;

			if (pref->type == nrec.type)
			{
				if (pref->type == TAME)
					continue;

				//if it's wild, we can find the key from the same type if distances are different
				if (*(u64*)pref->d == *(u64*)nrec.d)
					continue;
				//else
				//	ToLog("key found by same wild");
			}

			EcInt w, t;
			int TameType, WildType;
			if (pref->type != TAME)
			{
				memcpy(w.data, pref->d, sizeof(pref->d));
				if (pref->d[21] == 0xFF) memset(((u8*)w.data) + 22, 0xFF, 18);
				memcpy(t.data, nrec.d, sizeof(nrec.d));
				if (nrec.d[21] == 0xFF) memset(((u8*)t.data) + 22, 0xFF, 18);
				TameType = nrec.type;
				WildType = pref->type;
			}
			else
			{
				memcpy(w.data, nrec.d, sizeof(nrec.d));
				if (nrec.d[21] == 0xFF) memset(((u8*)w.data) + 22, 0xFF, 18);
				memcpy(t.data, pref->d, sizeof(pref->d));
				if (pref->d[21] == 0xFF) memset(((u8*)t.data) + 22, 0xFF, 18);
				TameType = TAME;
				WildType = nrec.type;
			}

			bool res = RecoverCollision(gPntToSolve, t, TameType, w, WildType, false, gPrivKey) || RecoverCollision(gPntToSolve, t, TameType, w, WildType, true, gPrivKey);
			if (!res)
			{
				printf("Collision Error\r\n");
				gTotalErrors++;
				continue;
			}
			gSolved = true;
			break;
		}
	}
}

void ShowStats(u64 tm_start, double exp_ops, double dp_val)
{
    (void)dp_val;
    auto now=GetTickCount64();
    csAddPoints.Enter();auto operations=PntTotalOps;csAddPoints.Leave();
    double rate=WallOperationsPerSecond(gStatsOps,operations,now-gStatsTime);
    auto count=db.GetBlockCnt();
    double observed=now>gStatsTime?double(count-gStatsDps)*86400000.0/(now-gStatsTime):0;
    printf("MAIN: %.2f Mops/s wall | DPs: %llu (+%.1f/day observed) | Err: %u | elapsed %.2f h",
           rate/1e6,count,observed,gTotalErrors.load(),(gElapsed+now-tm_start)/3600000.0);
    if(rate>0)printf(" | expected DP interval %.3f days",MeanDpIntervalSeconds(rate,gDP)/86400);
    if(rate>0 && exp_ops>0)printf(" | mean-work estimate %.0f days",exp_ops/rate/86400);
    printf("\n");
    gStatsTime=now;gStatsOps=operations;gStatsDps=count;
}

bool SolvePoint(EcPoint PntToSolve, int Range, int DP, EcInt* pk_res)
{
	if ((Range < 32) || (Range > 180))
	{
		printf("Unsupported Range value (%d)!\r\n", Range);
		return false;
	}
	if ((DP < 14) || (DP > 60)) 
	{
		printf("Unsupported DP value (%d)!\r\n", DP);
		return false;
	}

	printf("\r\nSolving point: Range %d bits, DP %d, start...\r\n", Range, DP);
    uint64_t total_kangs=(uint64_t)GpuCnt*gBlocks*BLOCK_SIZE*PNT_GROUP_CNT;
    auto plan=EstimateDp(Range,total_kangs,DP,sizeof(TListRec)*256ULL*256*256);
    double ops=plan.expected_operations, dp_val=std::exp2((double)DP), K=1.15*plan.overhead_factor;
    if(!plan.model_supported)printf("WARNING: DP is sparse relative to the walks; the empirical mean estimate is unreliable. Work scale includes a two-DP latency floor.\n");
    printf("Selected DP: %d; expected one stored point per 2^%d curve operations\n",DP,DP);
    printf("Estimated K with DP overhead: %.5f\n",K);
    printf("Work-model scale: 2^%.3f operations; estimated DP RAM %.1f MiB, records on disk %.1f GiB\n",log2(ops),plan.expected_ram_bytes/(1024*1024),plan.expected_records*35/(1024*1024*1024));
    printf("DP memory budget is an estimate, not a hard cap. Changing DP requires a fresh checkpoint.\n");
	gIsOpsLimit = false;
	double MaxTotalOps = 0.0;
	if (gMax > 0)
	{
		MaxTotalOps = gMax * ops;
		double ram_max = (32 + 4 + 4) * MaxTotalOps / dp_val; //+4 for grow allocation and memory fragmentation
		ram_max += sizeof(TListRec) * 256 * 256 * 256; //3byte-prefix table
		ram_max /= (1024 * 1024 * 1024); //GB
		printf("Max allowed number of ops: 2^%.3f, max RAM for DPs: %.3f GB\r\n", log2(MaxTotalOps), ram_max);
	}



	if (gResume.empty() && !gGenMode && gTamesFileName[0])
	{
		printf("load tames...\r\n");
		if (db.LoadFromFile(gTamesFileName))
		{
			printf("tames loaded\r\n");
			if (db.Header[0] != gRange)
			{
				printf("loaded tames have different range, they cannot be used, clear\r\n");
				db.Clear();
			}
		}
		else
			printf("tames loading failed\r\n");
	}

	SetRndSeed(0); //use same seed to make tames from file compatible
	PntTotalOps = 0;
	PntIndex = 0;
//prepare jumps
	EcInt minjump, t;
	minjump.Set(1);
	minjump.ShiftLeft(Range / 2 + 3);
	for (int i = 0; i < JMP_CNT; i++)
	{
		EcJumps1[i].dist = minjump;
		t.RndMax(minjump);
		EcJumps1[i].dist.Add(t);
		EcJumps1[i].dist.data[0] &= 0xFFFFFFFFFFFFFFFE; //must be even
		EcJumps1[i].p = ec.MultiplyG(EcJumps1[i].dist);
	}

	minjump.Set(1);
	minjump.ShiftLeft(Range - 10); //large jumps for L1S2 loops. Must be almost RANGE_BITS
	for (int i = 0; i < JMP_CNT; i++)
	{
		EcJumps2[i].dist = minjump;
		t.RndMax(minjump);
		EcJumps2[i].dist.Add(t);
		EcJumps2[i].dist.data[0] &= 0xFFFFFFFFFFFFFFFE; //must be even
		EcJumps2[i].p = ec.MultiplyG(EcJumps2[i].dist);
	}

	minjump.Set(1);
	minjump.ShiftLeft(Range - 10 - 2); //large jumps for loops >2
	for (int i = 0; i < JMP_CNT; i++)
	{
		EcJumps3[i].dist = minjump;
		t.RndMax(minjump);
		EcJumps3[i].dist.Add(t);
		EcJumps3[i].dist.data[0] &= 0xFFFFFFFFFFFFFFFE; //must be even
		EcJumps3[i].p = ec.MultiplyG(EcJumps3[i].dist);
	}
	SetRndSeed(GetTickCount64());

	Int_HalfRange.Set(1);
	Int_HalfRange.ShiftLeft(Range - 1);
	Pnt_HalfRange = ec.MultiplyG(Int_HalfRange);
	Pnt_NegHalfRange = Pnt_HalfRange;
	Pnt_NegHalfRange.y.NegModP();
	gPntToSolve = PntToSolve;

//prepare GPUs
	for (int i = 0; i < GpuCnt; i++)
		if (!GpuKangs[i]->Prepare(PntToSolve, Range, DP, EcJumps1, EcJumps2, EcJumps3))
		{
			GpuKangs[i]->Failed = true;
			printf("GPU %d Prepare failed\r\n", GpuKangs[i]->CudaIndex);
            gFatal=true;return false;
		}

	if(!gResume.empty()) LoadSession();
	u64 tm0 = GetTickCount64();
	printf("GPUs started...\r\n");

#ifdef _WIN32
	HANDLE thr_handles[MAX_GPU_CNT];
#else
	pthread_t thr_handles[MAX_GPU_CNT];
#endif

	u32 ThreadID;
	gSolved = false;
	ThrCnt = GpuCnt;
	for (int i = 0; i < GpuCnt; i++)
	{
#ifdef _WIN32
		thr_handles[i] = (HANDLE)_beginthreadex(NULL, 0, kang_thr_proc, (void*)GpuKangs[i], 0, &ThreadID);
#else
		if(pthread_create(&thr_handles[i], NULL, kang_thr_proc, (void*)GpuKangs[i])!=0) {fprintf(stderr,"cannot create worker thread\n");std::exit(1);}
#endif
	}

    gStatsOps=PntTotalOps;gStatsDps=db.GetBlockCnt();gStatsTime=tm0;
    if(!PauseWorkers()) {gFatal=true;gStopRequested=1;} else ResumeWorkers();
    u64 tm_stats = GetTickCount64(), tm_save=tm_stats;
	while (!gSolved && !gStopRequested && !gFatal)
	{
        for(int i=0;i<GpuCnt;i++)if(GpuKangs[i]->Failed || GpuKangs[i]->Finished)gFatal=true;
        if(gTotalErrors)gFatal=true;
        CheckNewPoints();
        if(!gCheckpoint.empty() && GetTickCount64()-tm_save >= (u64)gSaveSeconds*1000) {
         if(!PauseWorkers()) {gFatal=true;break;}
         CheckNewPoints();
         try {if(!gSolved && !gTotalErrors) SaveSession(gElapsed+GetTickCount64()-tm0);}
         catch(const std::exception& e){fprintf(stderr,"Checkpoint error: %s\n",e.what());gFatal=true;}
         tm_save=GetTickCount64();if(!gFatal)ResumeWorkers();
        }
		Sleep(10);
		if (GetTickCount64() - tm_stats > 10 * 1000)
		{
			ShowStats(tm0, plan.model_supported ? ops : 0, dp_val);
			tm_stats = GetTickCount64();
		}

		csAddPoints.Enter();long double currentOps=PntTotalOps;csAddPoints.Leave();
		if ((MaxTotalOps > 0.0) && (currentOps > MaxTotalOps))
		{
			gIsOpsLimit = true;
			printf("Operations limit reached\r\n");
			break;
		}
	}

    if(!gFatal) {
     if(!PauseWorkers())gFatal=true;
     else {
      if(!gSolved) CheckNewPoints();
      try{if(!gSolved && !gTotalErrors)SaveSession(gElapsed+GetTickCount64()-tm0);}
      catch(const std::exception& e){fprintf(stderr,"Final checkpoint error: %s\n",e.what());gFatal=true;}
     }
    }
	printf("Stopping work ...\r\n");
	for (int i = 0; i < GpuCnt; i++)
		GpuKangs[i]->Stop();
	while (ThrCnt)
		Sleep(10);
	for (int i = 0; i < GpuCnt; i++)
	{
#ifdef _WIN32
		CloseHandle(thr_handles[i]);
#else
		pthread_join(thr_handles[i], NULL);
#endif
	}

	if(gTotalErrors)gFatal=true;
	if (gFatal || (gStopRequested && !gSolved)) {db.Clear();return false;}
	if (gIsOpsLimit && !gSolved)
	{
		if (gGenMode)
		{
			printf("saving tames...\r\n");
			db.Header[0] = gRange; 
			if (db.SaveToFile(gTamesFileName))
				printf("tames saved\r\n");
			else
				printf("tames saving failed\r\n");
		}
		db.Clear();
		return false;
	}

	K = (double)PntTotalOps / pow(2.0, Range / 2.0);
	printf("Point solved, K: %.3f (with DP and GPU overheads)\r\n\r\n", K);
	db.Clear();
	*pk_res = gPrivKey;
	return true;
}

static long StrictInteger(const char* value) {
 char* end=nullptr;errno=0;long result=strtol(value,&end,10);
 if(errno || !value[0] || !end || *end)throw std::invalid_argument("invalid integer option");
 return result;
}
bool ParseCommandLine(int argc, char* argv[])
{
	bool gpuSet=false;
	int ci = 1;
	while (ci < argc)
	{
		char* argument = argv[ci];
		ci++;
        if(strcmp(argument,"--plan")==0){gPlan=true;continue;}
        if(strcmp(argument,"-turbo")==0){gTurbo=true;continue;}
        if(ci>=argc){fprintf(stderr,"Missing value for %s\n",argument);return false;}
        if(strcmp(argument,"-dp-memory-mib")==0){
         auto value=StrictInteger(argv[ci++]);
         if(value<1 || value>1048576){fprintf(stderr,"DP memory estimate budget must be 1..1048576 MiB\n");return false;}
         gDpMemoryMiB=value;continue;
        }
        if(strcmp(argument,"-checkpoint")==0){gCheckpoint=argv[ci++];continue;}
        if(strcmp(argument,"-resume")==0){gResume=argv[ci++];continue;}
        if(strcmp(argument,"-save-seconds")==0 || strcmp(argument,"-blocks")==0 || strcmp(argument,"-delay-ms")==0) {
         char* end=nullptr;long n=StrictInteger(argv[ci++]);end=(char*)"";
         long min=strcmp(argument,"-delay-ms")==0?0:1;
         long max=strcmp(argument,"-blocks")==0?256:86400;
         if(!end || *end || n<min || n>max){fprintf(stderr,"Invalid value for %s\n",argument);return false;}
         if(strcmp(argument,"-save-seconds")==0)gSaveSeconds=n;
         else if(strcmp(argument,"-blocks")==0)gBlocks=n;else gDelayMs=n;
         continue;
        }
		if (strcmp(argument, "-gpu") == 0)
		{
			if (ci >= argc)
			{
				printf("error: missed value after -gpu option\r\n");
				return false;
			}
			gpuSet=true;
            char* gpus = argv[ci];
            if(!gpus[0])return false;
			ci++;
			memset(gGPUs_Mask, 0, sizeof(gGPUs_Mask));
			for (int i = 0; i < (int)strlen(gpus); i++)
			{
				if ((gpus[i] < '0') || (gpus[i] > '9'))
				{
					printf("error: invalid value for -gpu option\r\n");
					return false;
				}
				gGPUs_Mask[gpus[i] - '0'] = 1;
			}
		}
		else
		if (strcmp(argument, "-dp") == 0)
		{
            if(strcmp(argv[ci],"auto")==0){gDpAuto=true;ci++;continue;}
            gDpAuto=false;
			long val = StrictInteger(argv[ci]);
			ci++;
			if ((val < 14) || (val > 60))
			{
				printf("error: invalid value for -dp option\r\n");
				return false;
			}
			gDP = val;
		}
		else
		if (strcmp(argument, "-range") == 0)
		{
			long val = StrictInteger(argv[ci]);
			ci++;
			if ((val < 32) || (val > 170))
			{
				printf("error: invalid value for -range option\r\n");
				return false;
			}
			gRange = val;
		}
		else
		if (strcmp(argument, "-start") == 0)
		{	
			if (!argv[ci][0] || strspn(argv[ci],"0123456789abcdefABCDEF")!=strlen(argv[ci]) || !gStart.SetHexStr(argv[ci]))
			{
				printf("error: invalid value for -start option\r\n");
				return false;
			}
			ci++;
			gStartSet = true;
		}
		else
		if (strcmp(argument, "-pubkey") == 0)
		{
			if (!gPubKey.SetHexStr(argv[ci]))
			{
				printf("error: invalid value for -pubkey option\r\n");
				return false;
			}
			ci++;
		}
		else
		if (strcmp(argument, "-tames") == 0)
		{
			if(strlen(argv[ci])>=sizeof(gTamesFileName))return false;
            strcpy(gTamesFileName, argv[ci]);
			ci++;
		}
		else
		if (strcmp(argument, "-max") == 0)
		{
			char* end=nullptr;errno=0;double val=strtod(argv[ci],&end);
            if(errno || !argv[ci][0] || !end || *end)return false;
			ci++;
			if (!std::isfinite(val) || val < 0.001)
			{
				printf("error: invalid value for -max option\r\n");
				return false;
			}
			gMax = val;
		}
		else
		{
			printf("error: unknown option %s\r\n", argument);
			return false;
		}
	}
	if(!gpuSet){
     if(!gPlan){fprintf(stderr,"Explicit -gpu selection is required\n");return false;}
     memset(gGPUs_Mask,0,sizeof(gGPUs_Mask));gGPUs_Mask[0]=1;
    }
    if(!gRange || (!gDP && !gDpAuto)){fprintf(stderr,"Specify -range and -dp\n");return false;}
    uint64_t selected=0;for(int i=0;i<MAX_GPU_CNT;i++)if(gGPUs_Mask[i])selected++;
    if(gDpAuto) {
     auto plan=ChooseDp(gRange,selected*(uint64_t)gBlocks*BLOCK_SIZE*PNT_GROUP_CNT,gDpMemoryMiB*1024*1024,sizeof(TListRec)*256ULL*256*256,gTurbo?32:60);
     gDP=plan.bits;
    }
    if(gTurbo && gDP>32){fprintf(stderr,"Turbo cubins support DP <=32; omit -turbo for larger DP values\n");return false;}
    if(gPlan) {
     if(!gCheckpoint.empty() || !gResume.empty()){fprintf(stderr,"--plan does not load or save checkpoints\n");return false;}
     return true;
    }
	if (!gPubKey.x.IsZero())
		if (!gStartSet || !gRange || !gDP)
		{
			printf("error: you must also specify -dp, -range and -start options\r\n");
			return false;
		}
	if (gTamesFileName[0] && !IsFileExist(gTamesFileName))
	{
		if (gMax == 0.0)
		{
			printf("error: you must also specify -max option to generate tames\r\n");
			return false;
		}
		gGenMode = true;
	}
    if(gPubKey.x.IsZero()){fprintf(stderr,"An explicit public-key target is required; implicit benchmarks are disabled\n");return false;}
    if(gGenMode){fprintf(stderr,"Use upstream for tames generation; this build requires a target\n");return false;}
    EcInt order, limit=gStart, width;
    order.SetHexStr("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141");
    width.Set(1);width.ShiftLeft(gRange);limit.Add(width);
    if(order.IsLessThanU(limit)){fprintf(stderr,"Search interval exceeds curve order\n");return false;}
    if(!gResume.empty()) {
     if(gCheckpoint.empty())gCheckpoint=gResume;
     if(gCheckpoint!=gResume){fprintf(stderr,"Resume and checkpoint must name the same file\n");return false;}
     SnapshotReader preflight(gResume);
     if(preflight.text(1024)!=SessionKey())throw std::runtime_error("checkpoint target/configuration mismatch");
    } else if(!gCheckpoint.empty() && std::filesystem::exists(gCheckpoint)) {
     fprintf(stderr,"Checkpoint exists; use -resume to continue it\n");return false;
    }
	return true;
}

int RunMain(int argc, char* argv[])
{
#ifdef _DEBUG	
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

	printf("********************************************************************************\r\n");
	printf("*                  RCKangaroo v4.0 (c) 2024-2026 RetiredCoder                  *\r\n");
	printf("********************************************************************************\r\n\r\n");

	printf("This software is free and open-source: https://github.com/RetiredC\r\n");
	printf("It demonstrates fast GPU implementation of SOTA v2 Kangaroo method for solving ECDLP\r\n");
	printf("This version is optimized for 4xxx and 5xxx cards, for older cards use previous versions for best performance!\r\n");
#ifdef _WIN32
	printf("Windows version\r\n");
#else
	printf("Linux version\r\n");
#endif

#ifdef DEBUG_MODE
	printf("DEBUG MODE\r\n\r\n");
#endif

    if(argc==1){Usage();return 2;}
    for(int i=1;i<argc;i++)if(strcmp(argv[i],"-h")==0 || strcmp(argv[i],"--help")==0){Usage();return 0;}
    signal(SIGINT,HandleStop);signal(SIGTERM,HandleStop);
	InitEc();
	SetRndSeed(GetTickCount64());
	gDP = 0;
	gRange = 0;
	gStartSet = false;
	gTamesFileName[0] = 0;
	gMax = 0.0;
	gGenMode = false;
	gIsOpsLimit = false;
	memset(gGPUs_Mask, 1, sizeof(gGPUs_Mask));
	try {if (!ParseCommandLine(argc, argv))return 2;}
    catch(const std::exception& e){fprintf(stderr,"Invalid configuration: %s\n",e.what());return 2;}
    if(gPlan) {
     uint64_t selected=0;for(int i=0;i<MAX_GPU_CNT;i++)if(gGPUs_Mask[i])selected++;
     auto plan=EstimateDp(gRange,selected*(uint64_t)gBlocks*BLOCK_SIZE*PNT_GROUP_CNT,gDP,sizeof(TListRec)*256ULL*256*256);
     if(!plan.model_supported)printf("WARNING: Sparse DP setting is outside the empirical model; work scale is not a reliable mean.\n");
     printf("Selected DP: %u\nEstimated DPs at work-model scale: %.0f\nEstimated DP RAM: %.1f MiB (budget %.0f MiB)\nEstimated DP record bytes on disk: %.1f GiB\nEmpirical overhead factor: %.5f\nOne stored DP per approximately 2^%u curve operations.\nEstimates assume the upstream empirical model and 40 RAM bytes per DP plus up to 32 MiB pool-page slack; this is not a hard RAM limit.\n",gDP,plan.expected_records,plan.expected_ram_bytes/(1024*1024),double(gDpMemoryMiB),plan.expected_records*35/(1024*1024*1024),plan.overhead_factor,gDP);
     return 0;
    }
    std::unique_ptr<CheckpointLock> lock;
    if(!gCheckpoint.empty()) {
     lock=std::make_unique<CheckpointLock>(gCheckpoint);
     if(gResume.empty() && std::filesystem::exists(gCheckpoint))throw std::runtime_error("checkpoint created by another run; use -resume");
    }

	InitGpus();

	if (!GpuCnt)
	{
		printf("No supported GPUs detected, exit\r\n");
		return 1;
	}

	pPntList = (u8*)malloc(MAX_CNT_LIST * GPU_DP_SIZE);
	pPntList2 = (u8*)malloc(MAX_CNT_LIST * GPU_DP_SIZE);
	TotalOps = 0;
	TotalSolved = 0;
	gTotalErrors = 0;
	IsBench = gPubKey.x.IsZero();

	if (!IsBench && !gGenMode)
	{
		printf("\r\nMAIN MODE\r\n\r\n");
		EcPoint PntToSolve, PntOfs;
		EcInt pk, pk_found;

		PntToSolve = gPubKey;
		if (!gStart.IsZero())
		{
			PntOfs = ec.MultiplyG(gStart);
			PntOfs.y.NegModP();
			PntToSolve = ec.AddPoints(PntToSolve, PntOfs);
		}
		x32.Set(1);
		x32.ShiftLeft(gRange - 5);
		Pntx32 = ec.MultiplyG(x32);
		PntToSolve = ec.AddPoints(PntToSolve, Pntx32); //for smooth edges

		char sx[100], sy[100];
		gPubKey.x.GetHexStr(sx);
		gPubKey.y.GetHexStr(sy);
		printf("Solving public key\r\nX: %s\r\nY: %s\r\n", sx, sy);
		gStart.GetHexStr(sx);
		printf("Offset: %s\r\n", sx);

		if (!SolvePoint(PntToSolve, gRange, gDP, &pk_found))
		{
			if (!gIsOpsLimit && !gStopRequested) {gFatal=true;printf("FATAL ERROR: SolvePoint failed\r\n");}
			goto label_end;
		}
		pk_found.Add(gStart);
		pk_found.Sub(x32);
		EcPoint tmp = ec.MultiplyG(pk_found);
		EcInt end=gStart, width; width.Set(1);width.ShiftLeft(gRange);end.Add(width);
        if (!tmp.IsEqual(gPubKey) || pk_found.IsLessThanU(gStart) || !pk_found.IsLessThanU(end))
		{
			gFatal=true;printf("FATAL ERROR: SolvePoint found incorrect key\r\n");
			goto label_end;
		}
		//happy end
		char s[100];
		pk_found.GetHexStr(s);
		printf("\r\nPRIVATE KEY: %s\r\n\r\n", s);
        fflush(stdout);
        if(!SavePrivateResult("RESULTS.TXT",s)) {
            fprintf(stderr,"ERROR: could not persist the key to RESULTS.TXT; retain the key printed above.\n");
            gFatal=true;
        }
	}
	else
	{
		if (gGenMode)
			printf("\r\nTAMES GENERATION MODE\r\n");
		else
			printf("\r\nBENCHMARK MODE\r\n");

		//solve points, show K
		while (1)
		{
			EcInt pk, pk_found;
			EcPoint PntToSolve;

			if (!gRange)
				gRange = 78;
			if (!gDP)
				gDP = 16;

			x32.Set(1);
			x32.ShiftLeft(gRange - 5);
			//generate random pk
			pk.RndBits(gRange);
			pk.Add(x32); //for smooth edges
			PntToSolve = ec.MultiplyG(pk);

			if (!SolvePoint(PntToSolve, gRange, gDP, &pk_found))
			{
				if (!gIsOpsLimit)
					printf("FATAL ERROR: SolvePoint failed\r\n");
				break;
			}
			pk.Sub(x32); //restore
			pk_found.Sub(x32);
			if (!pk_found.IsEqual(pk))
			{
				printf("FATAL ERROR: Found key is wrong!\r\n");
				break;
			}
			TotalOps += PntTotalOps;
			TotalSolved++;
			u64 ops_per_pnt = TotalOps / TotalSolved;
			double K = (double)ops_per_pnt / pow(2.0, gRange / 2.0);
			printf("Points solved: %d, average K: %.3f (with DP and GPU overheads)\r\n", TotalSolved, K);
			//if (TotalSolved >= 100) break; //dbg
		}
	}
label_end:
	for (int i = 0; i < GpuCnt; i++)
		delete GpuKangs[i];
	DeInitEc();
	free(pPntList2);
	free(pPntList);
 return gFatal || gTotalErrors ? 1:0;
}

int main(int argc,char** argv){try{return RunMain(argc,argv);}catch(const std::exception& e){fprintf(stderr,"Fatal: %s\n",e.what());return 1;}}

