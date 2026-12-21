// FAKE thư viện SD — ánh xạ "/" của thẻ vào một thư mục tạm trên máy (fake::sdRoot) để txqueue/config ghi-đọc THẬT.
// Chỉ các method code firmware gọi. FILE_WRITE = tạo mới hoặc ghi nối đuôi (giống SD Arduino).
#pragma once
#include <Arduino.h>
#include <memory>

#define FILE_READ 0x01
#define FILE_WRITE 0x13

struct FakeFileState;

class File {
 public:
  File() = default;
  explicit File(std::shared_ptr<FakeFileState> s) : s_(std::move(s)) {}
  explicit operator bool() const;
  bool isDirectory() const;
  const char* name() const;
  File openNextFile();
  int available();
  int read();
  int read(void* buf, size_t n);
  size_t write(const uint8_t* buf, size_t n);
  uint32_t size();
  void close();

 private:
  std::shared_ptr<FakeFileState> s_;
};

class SDClass {
 public:
  bool begin(uint8_t csPin);
  bool exists(const char* path);
  bool mkdir(const char* path);
  bool remove(const char* path);
  File open(const char* path, uint8_t mode = FILE_READ);
};
extern SDClass SD;
