#include "progress.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>

int main(void) {
    char dir[] = "/tmp/krackpot-progress-XXXXXX";
    assert(mkdtemp(dir));
    char path[256];
    snprintf(path, sizeof(path), "%s/state", dir);
    progress_t p, other;
    assert(progress_open_existing(&p,path,100,109)!=0);
    assert(progress_open(&p, path, 100, 109) == 0);
    assert(p.next == 100);
    assert(progress_open(&other, path, 100, 109) != 0);
    assert(progress_advance(&p, 3) == 0 && p.next == 103);
    assert(progress_save(&p) == 0);
    assert(progress_advance(&p, 4) == 0 && p.next == 107);
    progress_close(&p); /* crash: unsaved completed work repeats, never skipped */
    assert(progress_open(&p, path, 100, 109) == 0 && p.next == 103);
    assert(progress_advance(&p, 99) == 0 && p.next == 110);
    assert(progress_save(&p) == 0);
    progress_close(&p);
    assert(progress_open(&p, path, 100, 109) == 0 && p.next == 110);
    progress_close(&p);
    assert(progress_open(&p, path, 101, 109) != 0);
    FILE *f = fopen(path, "w"); assert(f); fputs("corrupt\n", f); fclose(f);
    assert(progress_open(&p, path, 100, 109) != 0);
    unlink(path);
    unsigned char policy[32]={1},changed[32]={2};
    assert(progress_open_policy(&p,path,100,109,policy)==0);
    assert(progress_advance(&p,3)==0);assert(progress_save(&p)==0);progress_close(&p);
    assert(progress_open_policy(&p,path,100,109,policy)==0 && p.next==103);progress_close(&p);
    assert(progress_open_policy(&p,path,100,109,changed)!=0);
    assert(progress_open(&p,path,100,109)!=0);
    /* A final-component alias must not acquire a different lock and fork
     * the same checkpoint history on its next atomic rename. */
    char alias[280],alias_lock[300];snprintf(alias,sizeof(alias),"%s.alias",path);
    assert(symlink(path,alias)==0);
    assert(progress_open_policy(&p,alias,100,109,policy)!=0);
    unlink(alias);snprintf(alias_lock,sizeof(alias_lock),"%s.lock",alias);unlink(alias_lock);
    assert(mkfifo(alias,0600)==0);
    assert(progress_open_policy(&p,alias,100,109,policy)!=0);
    unlink(alias);unlink(alias_lock);
    unlink(path);
    snprintf(path, sizeof(path), "%s/state.lock", dir); unlink(path);
    rmdir(dir);
    puts("progress tests passed");
    return 0;
}
