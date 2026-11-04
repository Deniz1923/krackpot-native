// GPL-3.0, see LICENSE.TXT.
#include "ResultFile.h"
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
bool SavePrivateResult(const std::string& path,const std::string& key){
 int fd=open(path.c_str(),O_CREAT|O_WRONLY|O_APPEND|O_NOFOLLOW|O_CLOEXEC,0600);
 if(fd<0)return false;
 if(fchmod(fd,0600)!=0){close(fd);return false;}
 FILE* file=fdopen(fd,"a");if(!file){close(fd);return false;}
 bool ok=fprintf(file,"PRIVATE KEY: %s\n",key.c_str())>0;
 if(fflush(file)!=0 || fsync(fd)!=0)ok=false;
 if(fclose(file)!=0)ok=false;
 return ok;
}
