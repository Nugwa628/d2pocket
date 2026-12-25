// Wi-Fi play: what the host keeps in mind about other phones' addresses, never more than kMostAddresses in one list.
#pragma once

#if D2_WIFI_PLAY

#include <cstdint>
#include <map>

#include "Source/StormMac/Win32Posix/WifiLimits.h"

namespace Win32Posix::Wifi {

enum class Worth { Nothing, Little, Everything };

template <class T> class Addresses {
public:
    T* Find(uint32_t nAddress) {
        const auto it = m_a.find(nAddress);
        return it == m_a.end() ? nullptr : &it->second.t;
    }
    // The address's entry, or a new one. In a full list the oldest worth nothing makes room, then the oldest worth little. Null: none may go.
    template <class F> T* Get(uint32_t nAddress, const F& fnWorth) {
        if (T* const pt = Find(nAddress)) {
            return pt;
        }
        if (m_a.size() >= kMostAddresses) {
            auto itGoes = m_a.end();
            for (auto it = m_a.begin(); it != m_a.end(); ++it) {
                const Worth e = fnWorth(it->second.t);
                if (e == Worth::Everything) {
                    continue;
                }
                const Worth eGoes = itGoes == m_a.end() ? Worth::Everything : fnWorth(itGoes->second.t);
                if (e < eGoes || (e == eGoes && it->second.nOrder < itGoes->second.nOrder)) {
                    itGoes = it;
                }
            }
            if (itGoes == m_a.end()) {
                return nullptr;
            }
            m_a.erase(itGoes);
        }
        Entry& t = m_a[nAddress];
        t.nOrder = m_nOrder++;
        return &t.t;
    }
    template <class F> bool HasRoom(const F& fnWorth) const {
        if (m_a.size() < kMostAddresses) {
            return true;
        }
        for (const auto& t : m_a) {
            if (fnWorth(t.second.t) != Worth::Everything) {
                return true;
            }
        }
        return false;
    }
    void Erase(uint32_t nAddress) { m_a.erase(nAddress); }
    void Clear() { m_a.clear(); }
    size_t Size() const { return m_a.size(); }

private:
    struct Entry {
        T t{};
        uint64_t nOrder = 0;
    };
    std::map<uint32_t, Entry> m_a;
    uint64_t m_nOrder = 0;
};

}  // namespace Win32Posix::Wifi

#endif
