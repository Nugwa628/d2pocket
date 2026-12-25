// Wi-Fi play: the encrypted connection (WifiTls.h), with Mbed TLS.
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiTls.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include <mbedtls/platform_util.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ciphersuites.h>
#include <psa/crypto.h>

namespace Win32Posix::Wifi::Tls {

namespace {

constexpr int kSuitePin[] = {MBEDTLS_TLS_ECJPAKE_WITH_AES_128_CCM_8, 0};
constexpr int kSuiteSecret[] = {MBEDTLS_TLS1_3_AES_128_CCM_SHA256, 0};
constexpr uint16_t kGroups[] = {MBEDTLS_SSL_IANA_TLS_GROUP_SECP256R1, MBEDTLS_SSL_IANA_TLS_GROUP_NONE};
constexpr size_t kRecordHead = 5;
constexpr size_t kMostRecordInGame = 16384 + 256;  // the standard's own limit
constexpr int kMostRecordsAtOnce = 4;              // in one Read without a byte for the caller
constexpr size_t kIdOnWire = 17;                   // the kind of connection, then the secret's name

// The host asks: known to everyone, so it proves nothing; the fresh keys do the hiding.
constexpr Secret kPublic{{}, {'D', '2', 'P', 'o', 'c', 'k', 'e', 't', ' ', 'P', 'I', 'N', ' ', 'o', 'f', 'f'}};

bool IsSecretEntry(Entry eEntry) { return eEntry == Entry::Again || eEntry == Entry::Collect; }

}  // namespace

const char* Name(Fault eFault) {
    switch (eFault) {
    case Fault::None: return "none";
    case Fault::WrongPin: return "wrong PIN";
    case Fault::TooManyPins: return "too many PINs";
    case Fault::UnknownSecret: return "unknown secret";
    case Fault::Late: return "late";
    case Fault::TooBig: return "too big";
    case Fault::Ended: return "ended";
    case Fault::Lost: return "lost";
    case Fault::Broken: return "broken";
    }
    return "?";
}

bool StartCrypto() { return psa_crypto_init() == PSA_SUCCESS; }

bool Random(uint8_t* p, size_t n) { return psa_generate_random(p, n) == PSA_SUCCESS; }

void Wipe(std::string* psText) { mbedtls_platform_zeroize(psText->data(), psText->size()); }

std::optional<Secret> NewSecret() {
    Secret tSecret;
    if (!Random(tSecret.aId.data(), tSecret.aId.size()) || !Random(tSecret.aKey.data(), tSecret.aKey.size()))
        return std::nullopt;
    return tSecret;
}

struct Channel::Impl {
    Io& m_tIo;
    const Limits m_tLimits;
    const bool m_bHost;
    const Entry m_eEntry;
    HostSide m_tHost;
    mbedtls_ssl_config m_tConfig;
    mbedtls_ssl_context m_tSsl;
    const Clock::time_point m_tEnd;
    std::array<uint8_t, 16> m_aId{};
    Fault m_eFault = Fault::None;
    bool m_bDone = false, m_bCounted = false;

    // The record that is arriving.
    uint8_t m_aHead[kRecordHead] = {};
    size_t m_nHead = 0, m_nBody = 0;
    size_t m_nHandshake = 0;
    int m_nRecordsInRead = 0;

    Impl(Io& tIo, Limits tLimits, bool bHost, Entry eEntry)
        : m_tIo(tIo), m_tLimits(tLimits), m_bHost(bHost), m_eEntry(eEntry), m_tEnd(Clock::now() + tLimits.tHandshake) {
        mbedtls_ssl_config_init(&m_tConfig);
        mbedtls_ssl_init(&m_tSsl);
    }
    ~Impl() {
        mbedtls_ssl_free(&m_tSsl);
        mbedtls_ssl_config_free(&m_tConfig);
    }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    bool Setup(const std::string& sPin, const Secret* ptSecret);
    bool SetupSecret(const Secret* ptSecret);
    int State() const { return m_tSsl.MBEDTLS_PRIVATE(state); }
    bool IsAtPinProof() const { return m_bHost && m_eEntry == Entry::Pin && State() == MBEDTLS_SSL_CLIENT_KEY_EXCHANGE; }
    bool CountTry();
    int FindKey(mbedtls_ssl_context* ptSsl, const uint8_t* pId, size_t nId);
    int Recv(uint8_t* p, size_t n);
    int Send(const uint8_t* p, size_t n);
    Step Fail(Fault eFault);
    Fault Explain(int nResult);
    int Over(int nResult);
};

bool Channel::Impl::CountTry() {
    if (m_bCounted)
        return true;
    m_bCounted = true;
    if (m_tHost.fnCountTry && m_tHost.fnCountTry())
        return true;
    m_eFault = Fault::TooManyPins;
    return false;
}

// Hands the library one record at a time, and refuses one that is too big before a byte of it is stored.
int Channel::Impl::Recv(uint8_t* p, size_t n) {
    const bool bInHead = m_nHead < kRecordHead;
    if (!bInHead && m_aHead[0] == MBEDTLS_SSL_MSG_HANDSHAKE && IsAtPinProof() && !CountTry())
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    const int nGot = m_tIo.Recv(p, std::min(n, bInHead ? kRecordHead - m_nHead : m_nBody));
    if (nGot == -1)
        return MBEDTLS_ERR_SSL_WANT_READ;
    if (nGot <= 0) {
        m_eFault = nGot == 0 ? Fault::Ended : Fault::Lost;
        return nGot == 0 ? 0 : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    const size_t nNew = size_t(nGot);
    if (!m_bDone && (m_nHandshake += nNew) > m_tLimits.nHandshakeBytes) {
        m_eFault = Fault::TooBig;
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    if (!bInHead) {
        m_nBody -= nNew;
        if (m_nBody == 0)
            m_nHead = 0;
        return nGot;
    }
    memcpy(m_aHead + m_nHead, p, nNew);
    m_nHead += nNew;
    if (m_nHead == kRecordHead) {
        m_nBody = size_t(m_aHead[3] << 8 | m_aHead[4]);
        if (m_nBody == 0 || m_nBody > (m_bDone ? kMostRecordInGame : m_tLimits.nRecord)) {
            m_eFault = Fault::TooBig;
            return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        }
        // Nobody greets again, and nobody needs warnings: they only cost this side time.
        if (m_bDone && (m_aHead[0] == MBEDTLS_SSL_MSG_HANDSHAKE || ++m_nRecordsInRead > kMostRecordsAtOnce)) {
            m_eFault = Fault::Broken;
            return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        }
    }
    return nGot;
}

int Channel::Impl::Send(const uint8_t* p, size_t n) {
    const int nSent = m_tIo.Send(p, n);
    return nSent > 0 ? nSent : nSent == -1 ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

// The kind is part of the proven name and of the question to the host, so one secret can't do the other's job.
int Channel::Impl::FindKey(mbedtls_ssl_context* ptSsl, const uint8_t* pId, size_t nId) {
    if (nId != kIdOnWire || pId[0] != uint8_t(m_eEntry))
        return MBEDTLS_ERR_SSL_UNKNOWN_IDENTITY;
    memcpy(m_aId.data(), pId + 1, m_aId.size());
    std::array<uint8_t, 32> aKey{};
    if (m_eEntry == Entry::HostAsks) {
        aKey = kPublic.aKey;
    } else if (!m_tHost.fnFind || !m_tHost.fnFind(m_eEntry, m_aId, &aKey)) {
        m_eFault = Fault::UnknownSecret;
        return MBEDTLS_ERR_SSL_UNKNOWN_IDENTITY;
    }
    const int nResult = mbedtls_ssl_set_hs_psk(ptSsl, aKey.data(), aKey.size());
    mbedtls_platform_zeroize(aKey.data(), aKey.size());
    return nResult;
}

bool Channel::Impl::SetupSecret(const Secret* ptSecret) {
    mbedtls_ssl_conf_tls13_key_exchange_modes(&m_tConfig, MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL);
    if (m_bHost) {
        mbedtls_ssl_conf_psk_cb(&m_tConfig, [](void* pSelf, mbedtls_ssl_context* ptSsl, const unsigned char* pId, size_t nId) {
            return static_cast<Impl*>(pSelf)->FindKey(ptSsl, pId, nId);
        }, this);
        return true;
    }
    if (m_eEntry == Entry::HostAsks)
        ptSecret = &kPublic;
    uint8_t aWire[kIdOnWire] = {uint8_t(m_eEntry)};
    memcpy(aWire + 1, ptSecret->aId.data(), ptSecret->aId.size());
    return mbedtls_ssl_conf_psk(&m_tConfig, ptSecret->aKey.data(), ptSecret->aKey.size(), aWire, sizeof aWire) == 0;
}

bool Channel::Impl::Setup(const std::string& sPin, const Secret* ptSecret) {
    if (mbedtls_ssl_config_defaults(&m_tConfig, m_bHost ? MBEDTLS_SSL_IS_SERVER : MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0)
        return false;
    const bool bPin = m_eEntry == Entry::Pin;
    const auto eVersion = bPin ? MBEDTLS_SSL_VERSION_TLS1_2 : MBEDTLS_SSL_VERSION_TLS1_3;
    mbedtls_ssl_conf_min_tls_version(&m_tConfig, eVersion);
    mbedtls_ssl_conf_max_tls_version(&m_tConfig, eVersion);
    mbedtls_ssl_conf_ciphersuites(&m_tConfig, bPin ? kSuitePin : kSuiteSecret);
    mbedtls_ssl_conf_groups(&m_tConfig, kGroups);
    if (!bPin && !SetupSecret(ptSecret))
        return false;
    if (mbedtls_ssl_setup(&m_tSsl, &m_tConfig) != 0)
        return false;
    if (bPin && mbedtls_ssl_set_hs_ecjpake_password(&m_tSsl, reinterpret_cast<const uint8_t*>(sPin.data()), sPin.size()) != 0)
        return false;
    mbedtls_ssl_set_bio(&m_tSsl, this,
        [](void* pSelf, const unsigned char* p, size_t n) { return static_cast<Impl*>(pSelf)->Send(p, n); },
        [](void* pSelf, unsigned char* p, size_t n) { return static_cast<Impl*>(pSelf)->Recv(p, n); }, nullptr);
    return true;
}

Channel::Channel(std::unique_ptr<Impl> p) : m_p(std::move(p)) {}
Channel::~Channel() = default;

std::unique_ptr<Channel> Channel::ForHost(HostSide tSide, Io& tIo, Limits tLimits) {
    auto p = std::make_unique<Impl>(tIo, tLimits, true, tSide.eEntry);
    const bool bReady = p->Setup(tSide.sPin, nullptr);
    Wipe(&tSide.sPin);
    p->m_tHost = std::move(tSide);
    return bReady ? std::unique_ptr<Channel>(new Channel(std::move(p))) : nullptr;
}

std::unique_ptr<Channel> Channel::ForGuest(GuestSide tSide, Io& tIo, Limits tLimits) {
    auto p = std::make_unique<Impl>(tIo, tLimits, false, tSide.eEntry);
    const bool bReady = p->Setup(tSide.sPin, &tSide.secret);
    Wipe(&tSide.sPin);
    mbedtls_platform_zeroize(tSide.secret.aKey.data(), tSide.secret.aKey.size());
    return bReady ? std::unique_ptr<Channel>(new Channel(std::move(p))) : nullptr;
}

// The first reason stays.
Channel::Step Channel::Impl::Fail(Fault eFault) {
    if (m_eFault == Fault::None)
        m_eFault = eFault;
    return Step::Failed;
}

Fault Channel::Impl::Explain(int nResult) {
    if (m_eEntry == Entry::Pin) {
        if (m_bHost && m_bCounted && nResult == MBEDTLS_ERR_SSL_INVALID_MAC)
            return Fault::WrongPin;
        const bool bProofSent = State() == MBEDTLS_SSL_SERVER_CHANGE_CIPHER_SPEC || State() == MBEDTLS_SSL_SERVER_FINISHED;
        if (!m_bHost && bProofSent && nResult == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE &&
            mbedtls_ssl_get_fatal_alert(&m_tSsl) == MBEDTLS_SSL_ALERT_MSG_BAD_RECORD_MAC)
            return Fault::WrongPin;
    }
    if (!m_bHost && IsSecretEntry(m_eEntry) && nResult == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE)
        return Fault::UnknownSecret;
    return Fault::Broken;
}

Channel::Step Channel::Handshake() {
    Impl& t = *m_p;
    if (t.m_bDone)
        return Step::Done;
    if (t.m_eFault != Fault::None)
        return Step::Failed;
    if (Clock::now() >= t.m_tEnd)
        return t.Fail(Fault::Late);
    // A proof that came with an earlier record is already in the library's buffer, past Recv.
    if (t.IsAtPinProof() && mbedtls_ssl_check_pending(&t.m_tSsl) && !t.CountTry())
        return Step::Failed;

    const int nResult = mbedtls_ssl_handshake_step(&t.m_tSsl);
    if (nResult == MBEDTLS_ERR_SSL_WANT_READ)
        return Step::WantRead;
    if (nResult == MBEDTLS_ERR_SSL_WANT_WRITE)
        return Step::WantWrite;
    if (nResult != 0)
        return t.Fail(t.Explain(nResult));
    if (!mbedtls_ssl_is_handshake_over(&t.m_tSsl))
        return Step::More;
    // A lookup that failed, or a try nobody counted, never ends in an open connection.
    if (t.m_eFault != Fault::None || (t.m_bHost && t.m_eEntry == Entry::Pin && !t.m_bCounted))
        return t.Fail(Fault::Broken);
    t.m_bDone = true;
    return Step::Done;
}

int Channel::Impl::Over(int nResult) {
    if (nResult == MBEDTLS_ERR_SSL_WANT_READ || nResult == MBEDTLS_ERR_SSL_WANT_WRITE)
        return 0;
    if (nResult == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
        m_eFault = Fault::Ended;
    else if (m_eFault == Fault::Ended || (m_eFault == Fault::None && nResult == 0))
        m_eFault = Fault::Lost;  // without the encrypted goodbye a stranger may have cut it
    else if (m_eFault == Fault::None)
        m_eFault = Fault::Broken;
    return -1;
}

bool Channel::Done() const { return m_p->m_bDone; }

int Channel::Read(uint8_t* p, size_t n) {
    if (!m_p->m_bDone || m_p->m_eFault != Fault::None)
        return -1;
    m_p->m_nRecordsInRead = 0;
    const int nResult = mbedtls_ssl_read(&m_p->m_tSsl, p, n);
    return nResult > 0 ? nResult : m_p->Over(nResult);
}

int Channel::Write(const uint8_t* p, size_t n) {
    if (!m_p->m_bDone || m_p->m_eFault != Fault::None)
        return -1;
    const int nResult = mbedtls_ssl_write(&m_p->m_tSsl, p, n);
    return nResult > 0 ? nResult : m_p->Over(nResult);
}

// Nobody waits for the goodbye: if it can't go out now, the other side sees a cut.
void Channel::Close() {
    if (m_p->m_bDone && m_p->m_eFault == Fault::None)
        (void)mbedtls_ssl_close_notify(&m_p->m_tSsl);
}

Fault Channel::Why() const { return m_p->m_eFault; }
const std::array<uint8_t, 16>& Channel::SecretId() const { return m_p->m_aId; }
int Channel::StateForTest() const { return m_p->State(); }

}  // namespace Win32Posix::Wifi::Tls

#endif
