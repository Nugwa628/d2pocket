// Wi-Fi play: the PIN and the limits on trying it (WifiPin.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiPin.h"

#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiTls.h"

namespace Win32Posix::Wifi::Tls {

namespace {

void Empty(std::string* psText) {
    Wipe(psText);
    psText->clear();
}

// Empty when there are no random numbers.
void SetRandomDigits(std::string* psDigits, size_t nDigits) {
    Empty(psDigits);
    while (psDigits->size() < nDigits) {
        uint8_t nByte;
        if (!Random(&nByte, 1))
            return Empty(psDigits);
        if (nByte < 250)  // so that every digit is as likely as the others
            *psDigits += char('0' + nByte % 10);
    }
}

}  // namespace

PinBook::Ticket::~Ticket() { Wipe(&sPin); }
PinBook::~PinBook() { Wipe(&m_sPin); }

std::string PinBook::NewPin() {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    m_bWasLocked |= m_nMost > 0 && m_nTries >= m_nMost;
    m_nPin++;
    m_nTries = 0;
    m_aPlaces.clear();
    SetRandomDigits(&m_sPin, m_bWasLocked ? kLongPinDigits : kPinDigits);
    m_nMost = m_sPin.empty() ? 0 : m_bWasLocked ? kLongPinTries : kPinTries;
    return m_sPin;
}

PinBook::Answer PinBook::Ask(uint32_t nAddress, Time tNow, Ticket* ptTicket) {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    if (m_nTries >= m_nMost)
        return Answer::TooMany;
    const auto tPlace = m_aPlaces.find(nAddress);
    if (tPlace != m_aPlaces.end() && tNow < tPlace->second.tUntil)
        return Answer::Wait;
    Wipe(&ptTicket->sPin);
    ptTicket->sPin = m_sPin;
    ptTicket->nPin = m_nPin;
    ptTicket->bCounted = false;
    return Answer::Yes;
}

bool PinBook::Count(uint32_t nAddress, Time tNow, Ticket* ptTicket) {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    if (ptTicket->bCounted || ptTicket->nPin != m_nPin || m_nTries >= m_nMost)
        return false;
    Place& tPlace = m_aPlaces[nAddress];
    if (tNow < tPlace.tUntil)
        return false;
    ptTicket->bCounted = true;
    m_nTries++;
    if (++tPlace.nTries >= kPinTriesPerAddress)
        tPlace = {0, tNow + kPinWait};
    return true;
}

bool PinBook::Right(uint32_t nAddress, Ticket* ptTicket) {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    if (!ptTicket->bCounted || ptTicket->nPin != m_nPin)
        return false;
    ptTicket->nPin = 0;
    m_nTries--;
    m_aPlaces.erase(nAddress);
    return true;
}

std::string PinBook::Pin() const {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_sPin;
}

int PinBook::Tries() const {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_nTries;
}

bool PinBook::Locked() const {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_nTries >= m_nMost;
}

}  // namespace Win32Posix::Wifi::Tls

#endif
