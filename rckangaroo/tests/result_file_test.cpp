#include "ResultFile.h"
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
static void check(bool v){if(!v)throw std::runtime_error("result persistence failed");}
int main(){
 char dir[]="/tmp/rck-result-XXXXXX";check(mkdtemp(dir));std::string path=std::string(dir)+"/result";
 check(SavePrivateResult(path,"0001"));
 std::ifstream file(path);std::string line;std::getline(file,line);check(line=="PRIVATE KEY: 0001");
 struct stat info;check(stat(path.c_str(),&info)==0 && (info.st_mode&0777)==0600);
 check(!SavePrivateResult(dir,"0002"));
 auto link=std::string(dir)+"/symlink";check(symlink(path.c_str(),link.c_str())==0);
 check(!SavePrivateResult(link,"0002"));std::filesystem::remove_all(dir);
}
