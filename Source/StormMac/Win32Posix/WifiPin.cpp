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

void PinBook::Change() {
    m_nPin++;
    m_nWrong = m_nOpen = 0;
    m_aPlaces.Clear();
    SetRandomDigits(&m_sPin, m_bLong ? kLongPinDigits : kPinDigits);
    m_nMost = m_sPin.empty() ? 0 : m_bLong ? kLongPinTries : kPinTries;
}

std::string PinBook::NewPin() {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    Change();
    return m_sPin;
}

PinBook::Answer PinBook::Ask(uint32_t nAddress, Time tNow, Ticket* ptTicket) {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    if (m_nWrong >= m_nMost)
        return Answer::TooMany;
    if (m_nWrong + m_nOpen >= m_nMost)
        return Answer::Wait;
    const auto fnWorth = [tNow](const Place& t) { return WorthOf(t, tNow); };
    const Place* const ptPlace = m_aPlaces.Find(nAddress);
    if (ptPlace ? tNow < ptPlace->tUntil : !m_aPlaces.HasRoom(fnWorth))
        return Answer::Wait;
    Wipe(&ptTicket->sPin);
    ptTicket->sPin = m_sPin;
    ptTicket->nPin = m_nPin;
    ptTicket->bCounted = ptTicket->bEnded = false;
    return Answer::Yes;
}

bool PinBook::Count(uint32_t nAddress, Time tNow, Ticket* ptTicket) {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    if (ptTicket->bCounted || ptTicket->nPin != m_nPin || m_nWrong + m_nOpen >= m_nMost)
        return false;
    Place* const ptPlace = m_aPlaces.Get(nAddress, [tNow](const Place& t) { return WorthOf(t, tNow); });
    if (!ptPlace || tNow < ptPlace->tUntil)
        return false;
    ptTicket->bCounted = true;
    m_nOpen++;
    if (++ptPlace->nTries >= kPinTriesPerAddress)
        *ptPlace = {0, tNow + kPinWait};
    return true;
}

bool PinBook::Right(uint32_t nAddress, Ticket* ptTicket) {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    if (!ptTicket->bCounted || ptTicket->bEnded || ptTicket->nPin != m_nPin)
        return false;
    ptTicket->bEnded = true;
    m_nOpen--;
    m_aPlaces.Erase(nAddress);
    return true;
}

PinBook::Lock PinBook::Wrong(Ticket* ptTicket) {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    if (!ptTicket->bCounted || ptTicket->bEnded || ptTicket->nPin != m_nPin)
        return Lock::No;
    ptTicket->bEnded = true;
    m_nOpen--;
    if (++m_nWrong < m_nMost)
        return Lock::No;
    if (m_bLong)
        return Lock::UsedUp;
    m_bLong = true;
    Change();
    return Lock::Longer;
}

bool PinBook::IsCurrent(const Ticket& tTicket) const {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    return tTicket.nPin == m_nPin;
}

bool PinBook::IsLong() const {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_bLong;
}

std::string PinBook::Pin() const {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_sPin;
}

int PinBook::Tries() const {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_nWrong + m_nOpen;
}

size_t PinBook::Places() const {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_aPlaces.Size();
}

bool PinBook::Locked() const {
    std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_nWrong >= m_nMost;
}

}  // namespace Win32Posix::Wifi::Tls

#endif
