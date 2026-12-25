// Wi-Fi play: saving (P7) refuses until it is built. Whoever builds it removes this test.
#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"

using namespace Win32Posix::Wifi;

namespace {

void TestSaves() {
    std::vector<NoteInfo> aNotes(1);
    CHECK(Notes("", &aNotes) == NotesState::Read && aNotes.empty());
    HostSaves tHost;
    Bundle tBundle;
    Owner tOwner;
    Verdict eVerdict = Verdict::Welcome;
    std::string sWhy;
    CHECK(!tHost.Begin(1, "Bram", true, &tBundle, &eVerdict, &sWhy) && eVerdict == Verdict::Failed && !sWhy.empty());
    eVerdict = Verdict::Welcome;
    CHECK(!tHost.Check(tBundle, &tOwner, &eVerdict) && eVerdict == Verdict::Failed);
    CHECK(tHost.Frame({}) == 0);
    CHECK(tHost.ToSend(1).pa == nullptr);
    CHECK(tHost.StateOf(1).eState == SaveState::None);
    CHECK(!tHost.AllConfirmed(1));
    CHECK(!tHost.IsFull());
    Secret tSecret;
    CHECK(!tHost.FindKey(tSecret.aId, &tSecret.aKey));
    Packed tKept;
    tKept.nNumber = 1;
    CHECK(tHost.Kept(tSecret.aId, 0, &tKept) == Keeps::Later && tKept.nNumber == 0 && tKept.pa == nullptr);
    CHECK(tHost.HasNewer(tOwner));

    GuestSaves tGuest;
    eVerdict = Verdict::Welcome;
    sWhy.clear();
    CHECK(!tGuest.Begin("Bram", true, &tBundle, &eVerdict, &sWhy) && eVerdict == Verdict::Failed && !sWhy.empty());
    CHECK(!tGuest.MakeNote(Game{}, 1, 1, tSecret));
    CHECK(!tGuest.BeforeSending(nullptr, 0));
    CHECK(tGuest.Arrived(tBundle) == SaveState::WriteFailed);
    uint32_t nWritten = 0;
    Print tCharacter{}, tStash{};
    CHECK(!tGuest.Open(1, &tSecret, &nWritten, &tCharacter, &tStash));
    const Collected tWeighed = tGuest.Weigh(tBundle, 2);
    CHECK(tWeighed.eWhat == Collected::Failed && !tWeighed.bMayDrop && !tWeighed.sWhy.empty());
    CHECK(tGuest.Decide(Choice::Take).eWhat == Collected::Failed);

    CHECK(ListUndelivered().empty());
    CHECK(!DeleteUndelivered(tSecret.aId));
    CHECK(FinishFrameFile("", false) == Recovered::Nothing);
}

}  // namespace

int main() {
    TestSaves();
    return Result();
}
