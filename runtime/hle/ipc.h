// Services: sessions, and the request buffer in the thread-local block.
#ifndef RUNTIME_HLE_IPC_H
#define RUNTIME_HLE_IPC_H

#include <stdint.h>

// Which service a session talks to. Stored in KObject::a of a session object.
enum ServiceId : uint32_t { kServiceSrv = 1, kServiceAptU = 2, kServiceFsUser = 3 };

constexpr uint32_t ipc_header(uint32_t command, uint32_t normal, uint32_t translate) {
  return (command << 16) | (normal << 6) | translate;
}

const char* service_name(uint32_t id);     // "srv:", "APT:U", ... for messages
void srv_request(uint32_t* cmd);           // the service manager; ipc_srv.cpp
void apt_request(uint32_t* cmd);           // the applet manager APT:U; ipc_apt.cpp
void fs_request(uint32_t* cmd);            // the file system fs:USER; ipc_fs.cpp

#endif  // RUNTIME_HLE_IPC_H
