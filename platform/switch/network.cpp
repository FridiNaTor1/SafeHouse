// See network.h.
#include "network.h"

#include <switch.h>

#include <mutex>

namespace CaneSwitch
{
namespace
{
std::mutex g_lock;
int g_users = 0;
bool g_nifm = false, g_sockets = false;
}  // namespace

Network::Network()
{
    std::lock_guard lock(g_lock);
    if (g_users++ != 0) return;
    g_nifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
    g_sockets = R_SUCCEEDED(socketInitializeDefault());
}
Network::~Network()
{
    std::lock_guard lock(g_lock);
    if (--g_users != 0) return;
    if (g_sockets) socketExit();
    if (g_nifm) nifmExit();
    g_sockets = g_nifm = false;
}
bool Network::Connected() const
{
    NifmInternetConnectionType type{};
    u32 strength = 0;
    NifmInternetConnectionStatus status{};
    return g_nifm && g_sockets && R_SUCCEEDED(nifmGetInternetConnectionStatus(&type, &strength, &status)) &&
           status == NifmInternetConnectionStatus_Connected;
}
}  // namespace CaneSwitch
