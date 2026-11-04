// Local RCKangaroo extensions, GPL-3.0 (see LICENSE.TXT).
#include "Checkpoint.h"
#include <array>
#include <cstring>
#include <cerrno>
#include <stdexcept>
#include <vector>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static void require(bool ok, const char* what) { if(!ok) throw std::runtime_error(what); }
static constexpr char magic[]="RCK-SESSION-V1\n";
CheckpointLock::CheckpointLock(const std::string& path) {
 fd=open((path+".lock").c_str(), O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
 if(fd<0) throw std::runtime_error("cannot open checkpoint lock");
 if(flock(fd, LOCK_EX|LOCK_NB)) {close(fd); fd=-1; throw std::runtime_error("checkpoint already in use");}
}
CheckpointLock::~CheckpointLock(){if(fd>=0) close(fd);}
SnapshotWriter::SnapshotWriter(const std::string& value):path(value) {
 tmp=path+".tmp.XXXXXX";
 int fd=mkstemp(tmp.data());
 require(fd>=0,"cannot create checkpoint temporary file");
 file=fdopen(fd,"wb");
 if(!file){close(fd);unlink(tmp.c_str());throw std::runtime_error("cannot open checkpoint stream");}
 hash=EVP_MD_CTX_new();
 if(!hash || EVP_DigestInit_ex(hash,EVP_sha256(),nullptr)!=1){
  if(hash) EVP_MD_CTX_free(hash);
  fclose(file);unlink(tmp.c_str());throw std::runtime_error("SHA256 initialization failed");
 }
 // No virtual/throwing serialization in the constructor.
 if(fwrite(magic,1,sizeof(magic)-1,file)!=sizeof(magic)-1 || EVP_DigestUpdate(hash,magic,sizeof(magic)-1)!=1){
  EVP_MD_CTX_free(hash);fclose(file);unlink(tmp.c_str());throw std::runtime_error("checkpoint header write failed");
 }
}
SnapshotWriter::~SnapshotWriter(){if(file)fclose(file);if(hash)EVP_MD_CTX_free(hash);if(!tmp.empty())unlink(tmp.c_str());}
void SnapshotWriter::bytes(const void* data,size_t size){require(file && fwrite(data,1,size,file)==size,"checkpoint write failed");require(EVP_DigestUpdate(hash,data,size)==1,"SHA256 update failed");}
void SnapshotWriter::u64(uint64_t value){uint8_t b[8];for(int i=0;i<8;i++)b[i]=value>>(8*i);bytes(b,8);}
void SnapshotWriter::text(const std::string& value){u64(value.size());bytes(value.data(),value.size());}
void SnapshotWriter::finish(){
 unsigned char digest[32];unsigned size=0;
 require(EVP_DigestFinal_ex(hash,digest,&size)==1 && size==32,"SHA256 finalization failed");
 require(fwrite(digest,1,32,file)==32 && fflush(file)==0 && fsync(fileno(file))==0,"checkpoint flush failed");
 int result=fclose(file);file=nullptr;require(result==0,"checkpoint close failed");
 require(rename(tmp.c_str(),path.c_str())==0,"checkpoint rename failed");tmp.clear();
 auto pos=path.find_last_of('/');std::string dir=pos==std::string::npos?".":(pos==0?"/":path.substr(0,pos));
 int fd=open(dir.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);require(fd>=0,"cannot open checkpoint directory");
 result=fsync(fd);close(fd);require(result==0,"checkpoint directory sync failed");
}
SnapshotReader::SnapshotReader(const std::string& path){
 file=fopen(path.c_str(),"rb");require(file,"cannot open checkpoint");
 EVP_MD_CTX* hash=nullptr;
 try{
  struct stat st;require(fstat(fileno(file),&st)==0 && S_ISREG(st.st_mode) && st.st_size>=(off_t)(sizeof(magic)-1+32),"checkpoint truncated or not a regular file");
  remaining=st.st_size-32;
  hash=EVP_MD_CTX_new();require(hash && EVP_DigestInit_ex(hash,EVP_sha256(),nullptr)==1,"SHA256 initialization failed");
  std::array<uint8_t,65536> buf;
  uint64_t left=remaining;
  while(left){size_t n=left>buf.size()?buf.size():left;require(fread(buf.data(),1,n,file)==n,"checkpoint read failed");require(EVP_DigestUpdate(hash,buf.data(),n)==1,"SHA256 update failed");left-=n;}
  uint8_t expected[32],actual[32];unsigned n=0;
  require(fread(expected,1,32,file)==32 && EVP_DigestFinal_ex(hash,actual,&n)==1 && n==32 && memcmp(expected,actual,32)==0,"checkpoint checksum mismatch");
  EVP_MD_CTX_free(hash);hash=nullptr;require(fseeko(file,0,SEEK_SET)==0,"checkpoint rewind failed");
  char header[sizeof(magic)-1];bytes(header,sizeof(header));require(memcmp(header,magic,sizeof(header))==0,"unsupported checkpoint version");
 }catch(...){if(hash)EVP_MD_CTX_free(hash);fclose(file);file=nullptr;throw;}
}
SnapshotReader::~SnapshotReader(){if(file)fclose(file);}
void SnapshotReader::bytes(void* data,size_t size){require(size<=remaining,"checkpoint section exceeds file");require(fread(data,1,size,file)==size,"checkpoint read failed");remaining-=size;}
uint64_t SnapshotReader::u64(){uint8_t b[8];bytes(b,8);uint64_t value=0;for(int i=0;i<8;i++)value|=(uint64_t)b[i]<<(8*i);return value;}
std::string SnapshotReader::text(size_t max_size){auto size=u64();require(size<=max_size && size<=remaining,"invalid checkpoint string length");std::string value(size,'\0');bytes(value.data(),size);return value;}
void SnapshotReader::finish(){require(remaining==0,"unexpected checkpoint data");}

void SnapshotWriter::counter(__uint128_t value){u64((uint64_t)(value>>64));u64((uint64_t)value);}
__uint128_t SnapshotReader::counter(){auto high=u64();auto low=u64();return ((__uint128_t)high<<64)|low;}
void SnapshotReader::skip(uint64_t size){require(size<=remaining,"checkpoint section exceeds file");require(fseeko(file,(off_t)size,SEEK_CUR)==0,"checkpoint seek failed");remaining-=size;}
