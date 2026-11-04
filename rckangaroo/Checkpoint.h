// Local RCKangaroo extensions, GPL-3.0 (see LICENSE.TXT).
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <openssl/evp.h>

class CheckpointLock {
 int fd=-1;
public:
 explicit CheckpointLock(const std::string& path);
 ~CheckpointLock();
 CheckpointLock(const CheckpointLock&)=delete;
 CheckpointLock& operator=(const CheckpointLock&)=delete;
};
class SnapshotWriter {
 std::string path,tmp;
 FILE* file=nullptr;
 EVP_MD_CTX* hash=nullptr;
public:
 explicit SnapshotWriter(const std::string& path);
 ~SnapshotWriter();
 void bytes(const void* data, size_t size);
 void u64(uint64_t value);
 void text(const std::string& value);
 void counter(__uint128_t value);
 void finish();
 SnapshotWriter(const SnapshotWriter&)=delete;
};
class SnapshotReader {
 FILE* file=nullptr;
 uint64_t remaining=0;
public:
 explicit SnapshotReader(const std::string& path);
 ~SnapshotReader();
 void bytes(void* data, size_t size);
 uint64_t u64();
 __uint128_t counter();
 void skip(uint64_t size);
 std::string text(size_t max_size);
 void finish();
 SnapshotReader(const SnapshotReader&)=delete;
};
