/* Inject file failures and process death into the actual checkpoint writer. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

enum {NORMAL,FAIL_FLUSH,FAIL_FILE_SYNC,FAIL_RENAME,FAIL_DIR_SYNC,KILL_BEFORE_RENAME,KILL_AFTER_RENAME};
static int fault,sync_calls;
static int injected_flush(FILE *f);
static int injected_sync(int fd);
static int injected_rename(const char *from,const char *to);
#define fflush injected_flush
#define fsync injected_sync
#define rename injected_rename
#include "../src/progress.c"
#undef fflush
#undef fsync
#undef rename

static int injected_flush(FILE *f){
    if(fault==FAIL_FLUSH){errno=ENOSPC;return EOF;}
    return fflush(f);
}
static int injected_sync(int fd){
    sync_calls++;
    if((fault==FAIL_FILE_SYNC && sync_calls==1) || (fault==FAIL_DIR_SYNC && sync_calls==2)){
        errno=EIO;return -1;
    }
    return fsync(fd);
}
static int injected_rename(const char *from,const char *to){
    if(fault==FAIL_RENAME){errno=EACCES;return -1;}
    if(fault==KILL_BEFORE_RENAME)kill(getpid(),SIGKILL);
    int result=rename(from,to);
    if(fault==KILL_AFTER_RENAME && result==0)kill(getpid(),SIGKILL);
    return result;
}

int main(void){
    char dir[]="/tmp/krackpot-checkpoint-faults-XXXXXX";assert(mkdtemp(dir));
    char path[256];snprintf(path,sizeof(path),"%s/state",dir);
    for(int shuffled=0;shuffled<=1;shuffled++)for(int kind=FAIL_FLUSH;kind<=KILL_AFTER_RENAME;kind++){
        progress_t p;fault=NORMAL;sync_calls=0;unlink(path);
        assert(progress_open(&p,path,100,199)==0);
        if(shuffled)assert(progress_enable_shuffle(&p,2)==1);
        p.next=103;assert(progress_save(&p)==0);progress_close(&p);
        if(kind>=KILL_BEFORE_RENAME){
            pid_t child=fork();assert(child>=0);
            if(!child){
                assert(progress_open(&p,path,100,199)==0);p.next=107;
                fault=kind;sync_calls=0;progress_save(&p);_exit(99);
            }
            int status;assert(waitpid(child,&status,0)==child);
            assert(WIFSIGNALED(status) && WTERMSIG(status)==SIGKILL);
        }else{
            assert(progress_open(&p,path,100,199)==0);p.next=107;
            fault=kind;sync_calls=0;assert(progress_save(&p)!=0);progress_close(&p);
        }
        fault=NORMAL;
        assert(progress_open(&p,path,100,199)==0);
        assert(p.next==(kind==FAIL_DIR_SYNC || kind==KILL_AFTER_RENAME?107:103));
        assert(p.shuffle_enabled==shuffled);progress_close(&p);
    }
    /* Process death can leave a temporary file, never an invalid main file. */
    DIR *d=opendir(dir);assert(d);struct dirent *entry;
    while((entry=readdir(d))){
        if(entry->d_name[0]=='.')continue;
        char file[512];snprintf(file,sizeof(file),"%s/%s",dir,entry->d_name);assert(unlink(file)==0);
    }
    closedir(d);assert(rmdir(dir)==0);
    puts("checkpoint fault injection: flush/fsync/rename failures and SIGKILL preserve valid old or new state");
    return 0;
}
