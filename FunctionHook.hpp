#pragma once

// Function hooks that work on every architecture gridoverview supports.
//
// Hyprland's CFunctionHook patches x86-64 machine code only; on any other
// architecture hook() returns false. On x86-64 this header hands everything
// to Hyprland unchanged. On aarch64 it supplies a hook with the same
// interface (hook(), unhook(), m_original), implemented in FunctionHook.cpp.

#include <cstdint>

#include <hyprland/src/plugins/PluginAPI.hpp>

namespace PluginHook {

#if defined(__x86_64__)

using CHook = CFunctionHook;

inline CHook* create(HANDLE owner, void* source, void* destination) {
    return HyprlandAPI::createFunctionHook(owner, source, destination);
}

inline bool remove(HANDLE owner, CHook* hook) {
    return HyprlandAPI::removeFunctionHook(owner, hook);
}

// Hyprland removes the hooks a plugin leaves behind when it unloads it.
inline void removeAll() {}

#elif defined(__aarch64__)

class CHook {
  public:
    CHook(void* source, void* destination);
    ~CHook();

    CHook(const CHook&)            = delete;
    CHook& operator=(const CHook&) = delete;

    // Redirects the source function to the destination. Can be called again after unhook().
    bool  hook();
    // Restores the source function. m_original stays callable.
    bool  unhook();

    // Runs the source function as if it were not hooked. Valid once hook() has succeeded.
    void* m_original = nullptr;

  private:
    bool     prepare();

    void*    m_source      = nullptr;
    void*    m_destination = nullptr;
    void*    m_trampoline  = nullptr; // the island the patched branch jumps to
    uint32_t m_originalInstruction = 0;
    uint32_t m_patchInstruction    = 0;
    bool     m_prepared            = false;
    bool     m_active              = false;
};

CHook* create(HANDLE owner, void* source, void* destination);
bool   remove(HANDLE owner, CHook* hook);
// Unhooks and frees every hook still alive. Call last in PLUGIN_EXIT.
void   removeAll();

#else
#error "gridoverview supports x86_64 and aarch64 only"
#endif

} // namespace PluginHook
