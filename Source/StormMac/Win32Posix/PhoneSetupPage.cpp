// PhoneSetup: the page the PC's browser gets (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetup.h"

namespace PhoneSetup {

const char* const kPage = R"PAGE(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>D2Pocket</title>
<link rel="icon" href="data:,">
<style nonce="@NONCE@">
:root {
    color-scheme: light dark;
    --back: #f7f3ea; --text: #2a2118; --dim: #6d5d43; --line: #d9cdb6;
    --drop: #fffdf7; --dash: #a5803f; --over: #f3e6c8;
    --edge: #8a6a32; --button: #4a3817; --main: #6b4f1f; --on-main: #fffdf7;
    --track: #e5dccb; --bar: #a5803f; --warn: #8f2f14;
}
@media (prefers-color-scheme: dark) {
    :root {
        --back: #0d0a08; --text: #eddeba; --dim: #b9a57e; --line: #3b2e1c;
        --drop: #1a130d; --dash: #8a6a32; --over: #2b2118;
        --edge: #c9ab70; --button: #eddeba; --main: #c9ab70; --on-main: #1a130d;
        --track: #2b2118; --bar: #c9ab70; --warn: #ff9d7a;
    }
}
* { box-sizing: border-box; }
[hidden] { display: none !important; }
body {
    margin: 0; background: var(--back); color: var(--text);
    font: 16px/1.45 system-ui, -apple-system, "Segoe UI", sans-serif; overflow-wrap: anywhere;
}
main { max-width: 960px; margin: 0 auto; padding: 26px; }
h1 { margin: 0 0 4px; font-size: 24px; line-height: 1.25; }
h2 { margin: 0 0 4px; font-size: 20px; line-height: 1.25; }
h1:focus { outline: none; }
p { margin: 0 0 8px; }
.dim { color: var(--dim); font-size: 14px; }
.warn { color: var(--warn); font-weight: 600; }
.lines { white-space: pre-line; }
button {
    font: inherit; padding: 9px 16px; border: 1.5px solid var(--edge); border-radius: 10px;
    background: transparent; color: var(--button); cursor: pointer;
}
button.main { background: var(--main); border-color: var(--main); color: var(--on-main); font-weight: 600; }
#pin-send, #stop-go, #done-more { margin-top: 8px; }
#view-patch button { margin: 8px 8px 0 0; }
button:disabled { opacity: .55; cursor: default; }
button:focus-visible, input:focus-visible { outline: 3px solid var(--bar); outline-offset: 2px; }
.drop {
    margin: 14px 0; padding: 30px 16px; text-align: center;
    border: 2px dashed var(--dash); border-radius: 12px; background: var(--drop);
}
.drop.over { background: var(--over); border-style: solid; }
.drop b { display: block; margin-bottom: 4px; font-size: 18px; }
.drop button { margin-top: 12px; }
.check { display: flex; gap: 10px; align-items: flex-start; margin: 0 0 12px; }
.check input { width: 18px; height: 18px; margin: 3px 0 0; flex: none; accent-color: var(--main); }
.check .dim { display: block; }
#pin {
    display: block; width: 100%; max-width: 270px; margin: 14px 0; padding: 10px 14px;
    font: 600 32px ui-monospace, Consolas, Menlo, monospace; letter-spacing: .14em;
    color: var(--text); background: var(--drop); border: 2px solid var(--edge); border-radius: 12px;
}
.row { display: flex; flex-wrap: wrap; gap: 4px 16px; justify-content: space-between; }
.track { height: 12px; margin: 8px 0; border-radius: 6px; background: var(--track); overflow: hidden; }
.track div { width: 0; height: 100%; background: var(--bar); }
#progress { margin: 18px 0; }
#characters { margin-top: 30px; padding-top: 24px; border-top: 1px solid var(--line); }
#characters .drop { padding: 20px 16px; }
#characters .drop b { font-size: 16px; }
ul { list-style: none; margin: 10px 0; padding: 0; }
#list li { display: flex; flex-wrap: wrap; gap: 0 14px; padding: 7px 0; border-bottom: 1px solid var(--line); }
#list b { min-width: 9em; }
#list .warn { flex-basis: 100%; }
#list button { margin-left: auto; }
.ask .choice { margin: 12px 0 0; }
.ask .choice button { margin: 0 0 4px; }
)PAGE"
#if D2_WIFI_PLAY
    R"PAGE(#kept h3 { margin: 22px 0 6px; font-size: 17px; }
#kept li { padding: 8px 0; border-bottom: 1px solid var(--line); }
#kept li span { display: block; }
#kept li button { margin: 6px 8px 0 0; }
)PAGE"
#endif
    R"PAGE(#game {
    font: inherit; max-width: 100%; padding: 7px 10px; border: 1.5px solid var(--edge); border-radius: 10px;
    background: var(--drop); color: var(--text);
}
.ask {
    margin: 10px 0; padding: 12px 14px;
    border: 1.5px solid var(--edge); border-radius: 10px; background: var(--drop);
}
.ask button { margin: 4px 8px 0 0; }
.spoken { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); white-space: nowrap; }
@media (max-width: 480px) {
    main { padding: 18px 16px; }
    .drop { padding: 22px 12px; }
    #list b { min-width: 100%; }
}
</style>
</head>
<body>
<main>
<noscript><p>This page needs JavaScript. Turn it on in your browser, then load the page again.</p></noscript>

<form id="view-pin" hidden>
    <h1 tabindex="-1"><label for="pin">Type the PIN shown on your phone</label></h1>
    <p id="pin-note" class="warn" role="alert"></p>
    <input id="pin" type="text" inputmode="numeric" autocomplete="off" spellcheck="false" aria-describedby="pin-note">
    <button id="pin-send" class="main" type="submit">Continue</button>
</form>

<section id="view-choose" hidden>
    <h1 id="choose-title" tabindex="-1"></h1>
    <p id="choose-text"></p>
    <p id="choose-note" class="dim"></p>
    <p id="choose-warn" class="warn" role="alert"></p>
    <div id="game-drop" class="drop">
        <b>Drag your Diablo II folder here</b>
        <span class="dim">Usually C:\Program Files (x86)\Diablo II</span><br>
        <button id="game-choose" type="button">Choose folder</button>
        <input id="game-input" type="file" webkitdirectory multiple hidden>
    </div>
    <label class="check">
        <input id="videos" type="checkbox">
        <span>Cutscene videos (0.5 GB)<span class="dim">Cutscenes do not play in the app yet.</span></span>
    </label>
    <p class="dim">You need Diablo II with Lord of Destruction, version 1.14d. The files go only to your phone.</p>
    <button id="choose-mod" type="button">Add a mod</button>
</section>

<section id="view-mod" hidden>
    <h1 id="mod-title" tabindex="-1"></h1>
    <p id="mod-text" class="lines"></p>
    <p id="mod-note" class="dim lines"></p>
    <p id="mod-warn" class="warn" role="alert"></p>
    <div id="mod-drop" class="drop">
        <b>Drag the mod’s folder or its patch_d2.mpq here</b>
        <button id="mod-choose" type="button">Choose folder</button>
        <button id="mod-choose-file" type="button">Choose file</button>
        <input id="mod-input" type="file" webkitdirectory multiple hidden>
        <input id="mod-input-file" type="file" accept=".mpq" hidden>
    </div>
    <button id="mod-back" type="button">Send Diablo II files instead</button>
</section>

<section id="view-found" hidden>
    <h1 id="found-title" tabindex="-1"></h1>
    <p id="found-text" class="lines"></p>
    <p id="found-note" class="lines"></p>
</section>

<section id="view-send" hidden>
    <h1 id="send-title" tabindex="-1">Copying to your phone</h1>
    <div id="progress">
        <div class="row"><span id="send-label"></span><span id="send-count"></span></div>
        <div id="send-track" class="track" role="progressbar" aria-labelledby="send-title" aria-valuemin="0"
             aria-valuemax="100"><div id="send-bar"></div></div>
        <div class="row dim"><span id="send-bytes"></span><span id="send-speed"></span></div>
    </div>
    <p id="send-lost" class="warn" role="status"></p>
    <p id="send-note"></p>
    <p class="dim">Keep this page open, and the app open on your phone, until it is done.</p>
</section>

<section id="view-stop" hidden>
    <h1 id="stop-title" tabindex="-1"></h1>
    <p id="stop-text"></p>
    <button id="stop-go" class="main" type="button"></button>
</section>

<section id="view-patch" hidden>
    <h1 id="patch-title" tabindex="-1"></h1>
    <p id="patch-text"></p>
    <p id="patch-note" class="dim"></p>
    <button id="patch-mod" class="main" type="button">Add it as a mod</button>
    <button id="patch-other" type="button">Choose another folder</button>
</section>

<section id="view-done" hidden>
    <h1 tabindex="-1">Done. Press Play on your phone.</h1>
    <p id="done-note"></p>
    <button id="done-more" type="button">Send more files</button>
    <button id="done-mod" type="button">Add a mod</button>
</section>

<section id="characters" aria-labelledby="characters-title" hidden>
    <h2 id="characters-title">Characters</h2>
    <p id="game-row" hidden><label for="game">Game:</label> <select id="game"></select></p>
    <p id="problem" class="warn" role="alert"></p>
    <p id="none">There are no characters on your phone yet.</p>
    <ul id="list" aria-labelledby="characters-title"></ul>
    <p id="more" class="dim"></p>
    <button id="backup" type="button">Download all</button>
    <p id="backup-note" class="warn" role="alert"></p>
    <div id="save-drop" class="drop">
        <b>Drag save files here to put them on your phone</b>
        <span class="dim">The files of a character (Name.d2s and the others with that name),
            or a zip from “Download all”</span><br>
        <button id="save-choose" type="button">Choose files</button>
        <input id="save-input" type="file" accept=".d2s,.key,.map,.ma0,.ma1,.ma2,.ma3,.zip" multiple hidden>
    </div>
)PAGE"
#if D2_WIFI_PLAY
    R"PAGE(    <div id="kept" hidden>
        <h3 id="kept-title">Saves from Wi-Fi games</h3>
        <p id="kept-problem" class="warn"></p>
        <p id="kept-about" class="dim">Your phone keeps these for players who haven’t got them yet. They get them when they join
            the next Wi-Fi game that you host with the same game or mod. Your phone keeps them for at least 30 days.</p>
        <ul id="kept-list" aria-labelledby="kept-title"></ul>
        <ul id="aside-list" aria-labelledby="kept-title"></ul>
        <h3 id="copies-title">Copies from before Wi-Fi games</h3>
        <p id="copies-about" class="dim">Your phone makes one before each Wi-Fi game, and before a save from another phone replaces
            yours. It keeps the newest three for each character. One stays longer if much was gone from the shared stash after the
            game, or if the character was deleted before.</p>
        <ul id="copies-list" aria-labelledby="copies-title"></ul>
        <p id="copies-older" class="dim"></p>
    </div>
)PAGE"
#endif
    R"PAGE(    <div id="questions"></div>
    <ul id="results" role="status"></ul>
</section>

<p id="spoken" class="spoken" role="status"></p>
</main>

<script nonce="@NONCE@">
"use strict";

const kMaxChunk = 8 * 1024 * 1024;
const kMaxCharacterBody = 1024 * 1024;
const kMaxZip = 64 * 1024 * 1024;
const kMaxForeignZip = 256 * 1024 * 1024;  // taken apart on the PC, for its characters alone
const kRestoreMs = 600000;
const kStashNames = ["SharedStash-Softcore.d2pstash", "SharedStash-Hardcore.d2pstash"];
const kMaxDepth = 3;
const kMaxEntries = 20000;
const kStallMs = 20000;
const kSettleMs = 60000;
const kMaxModList = 65536;
const kLabelFile = "d2pocket.txt";
const kThisApp = "com.d2pocket.app";
// Median XL 2012's patch: its characters may come from the app that has only that mod.
const kOldAppPatch = "5a9da6ea9aa0cf229a011407a1ece89f56652fb7079c4328ffb4e6b7696b1f9b";
const kSaveTypes = ["d2s", "key", "map", "ma0", "ma1", "ma2", "ma3"];

const $ = (id) => document.getElementById(id);
const wait = (ms) => new Promise((done) => setTimeout(done, ms));

// ---- Talking to the phone ----

// kind: "token" (ask for the PIN), "lost" (no answer), "refused" (another answer), "unreadable" (a file on this PC).
class Failure extends Error {
    constructor(kind, name = "") {
        super(kind);
        this.kind = kind;
        this.name = name;
    }
}

let token = "";
try { token = sessionStorage.getItem("d2p-token") || ""; } catch { /* storage is off: a reload asks again */ }

function setToken(value) {
    token = value;
    try { sessionStorage.setItem("d2p-token", value); } catch { /* as above */ }
}

async function request(method, path, body, read = "json", timeout = kStallMs) {
    const stop = new AbortController();
    const timer = setTimeout(() => stop.abort(), timeout);
    const headers = token ? { "X-D2P-Token": token } : {};
    let status, answer, stash;
    try {
        const response = await fetch(path, { method, headers, body, cache: "no-store", signal: stop.signal });
        status = response.status;
        stash = response.headers.get("X-D2P-Stash");
        answer = await (response.ok && read === "blob" ? response.blob() : response.json().catch(() => ({})));
    } catch {
        throw new Failure("lost");
    } finally {
        clearTimeout(timer);
    }
    if (status === 401) throw new Failure("token");
    return { status, answer, stash };
}

// XMLHttpRequest, as fetch does not tell how much of a body has gone out.
function sendChunk(path, name, offset, blob, isLast, onProgress) {
    return new Promise((resolve, reject) => {
        const xhr = new XMLHttpRequest();
        let last = performance.now(), patience = kStallMs;
        const timer = setInterval(() => {
            if (performance.now() - last > patience) xhr.abort();
        }, 1000);
        const lost = () => reject(new Failure("lost"));
        xhr.upload.onprogress = (event) => {
            last = performance.now();
            onProgress(Math.min(event.loaded, blob.size));
        };
        // The phone writes out the whole file and checks it before it answers.
        xhr.upload.onload = () => {
            if (isLast) patience = kSettleMs;
        };
        xhr.onload = () => {
            if (xhr.status === 401) return reject(new Failure("token"));
            let answer = {};
            try { answer = JSON.parse(xhr.responseText); } catch { /* the status is enough */ }
            resolve({ status: xhr.status, answer });
        };
        xhr.onerror = lost;
        xhr.onabort = lost;
        xhr.onloadend = () => clearInterval(timer);
        xhr.open("POST", path + "?f=" + encodeURIComponent(name) + "&o=" + offset);
        xhr.setRequestHeader("X-D2P-Token", token);
        xhr.send(blob);
    });
}

// ---- Views ----

const views = ["pin", "choose", "mod", "found", "send", "stop", "patch", "done"];
let view = "";

function show(name) {
    if (view === name) return;
    view = name;
    for (const each of views) $("view-" + each).hidden = each !== name;
    if (name !== "send") document.title = "D2Pocket";
    if (name === "pin") listed = false;
    showCharacters();
    (name === "pin" ? $("pin") : $("view-" + name).querySelector("h1")).focus();
}

let task = "";          // the phone's: "game" or "mod"
let listed = false;     // the characters have been read since the PIN

// Not beside a mod that is being added: its characters would go to another game.
function showCharacters() {
    $("characters").hidden = !listed || task === "mod";
}

// Empty lines take no room.
function put(id, text) {
    $(id).textContent = text || "";
    $(id).hidden = !text && !$(id).hasAttribute("role");
}

// As the phone writes it: "1.5 GB", or "49 MB" for less than one.
function amount(bytes, round = Math.round, giga = bytes >= 1e9) {
    return giga ? (round(bytes / 1e8) / 10).toFixed(1) + " GB" : round(bytes / 1e6) + " MB";
}

// Where every failure ends that the code around it did not handle.
function fail(error) {
    if (!(error instanceof Failure)) throw error;
    if (error.kind === "token") askPin("Please type the PIN again. Check the phone for a new PIN.");
    else if (error.kind === "lost") showStop("Can’t reach your phone",
        "Keep the app open on your phone, on the same Wi-Fi as this PC. Then try again.", "Try again", enter);
    else showStop("That did not work", "Your phone did not take the files. Try again.", "Try again", enter);
}

function showStop(title, text, button, action) {
    put("stop-title", title);
    put("stop-text", text);
    $("stop-go").textContent = button;
    $("stop-go").onclick = action;
    show("stop");
}

// ---- The PIN ----

let pinBusy = false;

function askPin(note) {
    setToken("");
    put("pin-note", note);
    $("pin").value = "";
    show("pin");
}

async function sendPin() {
    const digits = $("pin").value.replace(/\D/g, "");
    if (pinBusy) return;
    if (digits.length !== 6) return put("pin-note", "The PIN has six digits.");
    pinBusy = true;
    $("pin").readOnly = true;
    $("pin-send").disabled = true;
    let right = false;
    try {
        for (;;) {
            const { status, answer } = await request("POST", "/api/pin", digits);
            if (status === 200) {
                setToken(answer.token);
                right = true;
                break;
            }
            if (answer.error === "locked") {
                put("pin-note", "Too many wrong PINs. Close the setup on your phone and open it again.");
                break;
            }
            const wrong = "That PIN is not right. Check the phone for a new PIN.";
            const ms = Math.max(Number(answer.wait) || 0, 250);
            const until = ms > 2000 ? " You can try again in " + Math.ceil(ms / 1000) + " seconds." : "";
            if (status === 403) put("pin-note", wrong + until);
            else if (status === 429) put("pin-note", until.trim());
            else throw new Failure("lost");
            await wait(ms);
            put("pin-note", status === 403 ? wrong : "");
            if (status === 403) break;
        }
    } catch {
        put("pin-note", "Can’t reach your phone. Check that it still shows a PIN, then try again.");
    }
    pinBusy = false;
    $("pin").readOnly = false;
    $("pin-send").disabled = false;
    if (right) {
        put("pin-note", "");
        return enter();
    }
    $("pin").value = "";
    $("pin").focus();
}

$("view-pin").addEventListener("submit", (event) => {
    event.preventDefault();
    sendPin();
});
$("pin").addEventListener("input", () => {
    if ($("pin").value.replace(/\D/g, "").length === 6) sendPin();
});

// ---- After the PIN ----

let files = [];     // as /api/status lists them
let games = [];     // the same: Diablo II first, then the mods
let job = null;     // what is being sent, or stopped half-way

async function readStatus() {
    const { status, answer } = await request("GET", "/api/status");
    if (status !== 200 || !Array.isArray(answer.files)) throw new Failure("refused");
    files = answer.files;
    task = answer.task;
    showCharacters();
    takeGames(Array.isArray(answer.games) ? answer.games : []);
    return answer;
}

// Keeps the session alive while a folder is chosen, and follows the phone when it goes over to a mod or back.
let ticks = 0;
setInterval(async () => {
    if (!token || view === "pin") return;
    // Seldom while sending: on a connection just used, browsers send a stuck chunk again and hide the break.
    if (++ticks % 4 && job && job.active) return;
    const before = view;
    try {
        const status = await readStatus();
        const shown = { choose: "game", done: "game", mod: "mod", found: "mod" }[view];
        if (view === before && shown && !job && !looking && status.task && status.task !== shown) showStatus(status);
    } catch { /* the next real request tells */ }
}, 5000);

// False: a file is still being written.
async function setTask(name) {
    const { status, answer } = await request("POST", "/api/task?t=" + name);
    if (status !== 200 && answer.error !== "busy") throw new Failure("refused");
    if (status === 200) task = answer.task;
    showCharacters();
    return status === 200;
}

async function goTo(task) {
    try {
        if (!await setTask(task)) throw new Failure("refused");
        showStatus(await readStatus());
    } catch (error) {
        fail(error);
    }
}

async function enter() {
    try {
        const status = await readStatus();
        loadCharacters();
        if (job && job.active) show("send");
        else if (job) send(job);
        else showStatus(status);
    } catch (error) {
        fail(error);
    }
}

const hasAll = () => files.every((file) => file.optional || file.have);
const fileName = (name) => name.includes(".") ? name : name + ".mpq";

function showStatus(status, note = "") {
    if (status.task === "mod") return showModStatus(status);
    put("done-note", [status.note, note].filter(Boolean).join(" "));
    if (status.state === "ready") return show("done");
    // Without the files at hand, after a reload, a patch in question can only be chosen again.
    const told = ["missing", "badfile", "nospace", "foreignpatch"].includes(status.state);
    showChoose(told ? status : {
        text: hasAll() ? "Your phone has all the files it needs. You can send them again, or add the videos." :
            status.state === "copying" ? "Choose the folder again to go on where it stopped." : "",
    }, note);
}

function showModStatus(status) {
    if (status.state === "modfound") {
        put("found-title", status.title);
        put("found-text", status.text);
        put("found-note", status.note);
        return show("found");
    }
    if (status.state === "modcopying") return showMod({ text: "Choose the folder again to go on where it stopped." });
    showMod(status.state === "modwaiting" ? {} : status);
}

function showMod(words, warn = "") {
    put("mod-title", words.title || "Add a mod to your phone");
    put("mod-text", words.text);
    put("mod-note", words.note);
    put("mod-warn", warn);
    show("mod");
}

// The patch is not the original. The files are still at hand, so the same folder can be sent as a mod.
function askPatch(run, status) {
    put("patch-title", status.title);
    put("patch-text", status.text);
    put("patch-note", status.note);
    $("patch-mod").onclick = () => startMod(run.source).catch(fail);
    $("patch-other").onclick = () => {
        job = null;
        showChoose({});
    };
    show("patch");
}

function showChoose(words, note = "", warn = "") {
    put("choose-title", words.title || "Send Diablo II to your phone");
    put("choose-text", words.text);
    put("choose-note", [words.note, note].filter(Boolean).join(" "));
    put("choose-warn", warn);
    show("choose");
}

$("done-more").onclick = () => showChoose({
    text: "Your phone has all the files it needs. You can send them again, or add the videos.",
});
$("done-mod").onclick = $("choose-mod").onclick = () => goTo("mod");
$("mod-back").onclick = () => goTo("game");

// ---- Finding the files ----

// Each file found is {dir, depth, name, open}; open() gives its File. Only names are looked at here.

function fromList(list) {
    const data = new Set();
    const found = Array.from(list, (file) => {
        const parts = (file.webkitRelativePath || file.name).split("/");
        const at = parts.slice(0, -1).findIndex(isData);
        if (at >= 0) data.add(parts.slice(0, at + 1).join("/"));
        return {
            dir: parts.slice(0, -1).join("/"), depth: Math.max(0, parts.length - 2), name: file.name,
            open: async () => file,
        };
    }).filter((file) => file.depth <= kMaxDepth);
    return { entries: [], files: found, data: [...data] };
}

// The entries of a drop. They are gone once the event is over, so this runs inside it.
function dropped(transfer) {
    const items = Array.from(transfer.items || []).filter((item) => item.kind === "file");
    const entries = items.map((item) => item.webkitGetAsEntry && item.webkitGetAsEntry()).filter(Boolean);
    return entries.length ? { entries, files: [], data: [] } : fromList(transfer.files);
}

function readFolder(entry, onEntry) {
    const reader = entry.createReader();
    return new Promise((done) => {
        // A call returns 100 entries at most; an empty one is the end. A folder that can't be read counts as empty.
        const next = () => reader.readEntries((entries) => {
            if (!entries.length || !entries.every(onEntry)) return done();
            next();
        }, done);
        next();
    });
}

// Whether there is a file in the folder, at any depth.
async function holdsFile(folder) {
    const queue = [folder];
    let found = false;
    for (let i = 0; i < queue.length && i < 200 && !found; i++) {
        await readFolder(queue[i], (entry) => {
            if (entry.isDirectory) queue.push(entry);
            else found = true;
            return !found;
        });
    }
    return found;
}

// Goes through the folders level by level, so that the limit cuts off the deepest ones.
async function walk({ entries, files: found, data }, isWanted, maxDepth) {
    const dataFolders = [];
    let left = kMaxEntries;
    const queue = [];
    const take = (entry, dir, depth) => {
        if (entry.isDirectory) {
            if (isData(entry.name)) dataFolders.push({ entry, path: dir + "/" + entry.name });
            if (depth <= maxDepth) queue.push({ entry, dir: dir + "/" + entry.name, depth });
        } else if (isWanted(entry.name)) {
            found.push({
                dir, depth: Math.max(0, depth - 1), name: entry.name,
                open: () => new Promise((done, failed) => entry.file(done, failed)),
            });
        }
        return --left > 0;
    };
    for (const entry of entries) take(entry, "", 0);
    for (let i = 0; i < queue.length && left > 0; i++) {
        const { entry, dir, depth } = queue[i];
        await readFolder(entry, (child) => take(child, dir, depth + 1));
    }
    if (isWanted === isModFile) {
        for (const { entry, path } of dataFolders) if (await holdsFile(entry)) data.push(path);
    }
    return found.filter((file) => isWanted(file.name));
}

// The folder with the most of the wanted names, the shallowest of equals: a Map from short name to file.
function pickFolder(found, wanted) {
    const folders = new Map();
    for (const file of found) {
        const name = file.name.toLowerCase().replace(/\.mpq$/, "");
        if (!wanted.has(name)) continue;
        if (!folders.has(file.dir)) folders.set(file.dir, { depth: file.depth, files: new Map() });
        const folder = folders.get(file.dir);
        if (!folder.files.has(name)) folder.files.set(name, file);
    }
    let best = { depth: 0, files: new Map() };
    for (const folder of folders.values()) {
        const more = folder.files.size - best.files.size;
        if (more > 0 || (more === 0 && folder.depth < best.depth)) best = folder;
    }
    return best.files;
}

// What the phone judges a mod by.
const isModFile = (name) => /\.(mpq|dll|exe|zip)$|^d2se_setup\.ini$/i.test(name);
const isMpq = (name) => /\.mpq$/i.test(name);
const isData = (name) => /^data$/i.test(name);

let looking = false;

async function takeFiles(source) {
    if (looking || !["choose", "done", "mod"].includes(view)) return;
    looking = true;
    const wantsMod = view === "mod";
    const wasFolder = source.entries.some((entry) => entry.isDirectory) || source.files.some((file) => file.dir);
    if (view === "done") showChoose({});
    put("choose-warn", "");
    put("mod-warn", "");
    say("Looking for the files");
    try {
        const all = { found: await walk(source, isModFile, kMaxDepth), data: source.data };
        // The phone may have gone over to a mod since this page asked.
        if (wantsMod || (await readStatus()).task === "mod") return await startMod(all);
        const withVideos = $("videos").checked;
        const wanted = new Set(files.filter((file) => withVideos || !file.optional).map((file) => file.name));
        const picked = pickFolder(all.found.filter((file) => isMpq(file.name)), wanted);
        if (!picked.size && !wasFolder) {
            return put("choose-warn",
                "That is not a folder. Drag in the whole Diablo II folder, or use “Choose folder”.");
        }
        if (!picked.size && hasAll()) {
            return put("choose-warn", "None of the files are in that folder. Choose your Diablo II folder.");
        }
        const next = { files: new Map(), bad: new Set(), notes: [], active: false, source: all };
        for (const { name } of files) {
            if (!picked.has(name)) continue;
            const file = await picked.get(name).open().catch(() => { throw new Failure("unreadable", name); });
            next.files.set(name, file);
        }
        if (withVideos && !files.some((file) => file.optional && picked.has(file.name))) {
            next.notes.push("That folder has no cutscene videos. The game runs without them.");
        }
        job = next;
        send(job);
    } catch (error) {
        if (error.kind === "unreadable") showUnreadable(error.name);
        else fail(error);
    } finally {
        looking = false;
    }
}

function showUnreadable(name) {
    const why = "Your PC can’t read " + fileName(name) + " any more. Check that the folder is still there, " +
        "then choose it again.";
    const wasMod = job ? job.mod : view === "mod";
    job = null;
    if (wasMod) showMod({}, why);
    else showChoose({}, "", why);
}

// ---- A mod ----

// The path as the phone gets it, and gives it back in its answers.
const modPath = (path) => path.replace(/^\//, "").replace(/\p{Cs}/gu, "\uFFFD");
const hasControl = (path) => /\p{Cc}/u.test(path);

async function startMod({ found, data }) {
    const run = {
        mod: true, list: new Map(), data: [...new Set(data.map(modPath))].filter((path) => !hasControl(path)),
        same: new Set(), different: new Set(), ini: "", files: new Map(), bad: new Set(), notes: [], active: false,
    };
    try {
        for (const entry of found) {
            const path = modPath(entry.dir + "/" + entry.name);
            if (hasControl(path) || run.list.has(path)) continue;
            // Of a program only the name counts.
            run.list.set(path, await entry.open().catch(() => {
                if (isMpq(entry.name)) throw new Failure("unreadable", entry.name);
                return new File([], entry.name, { lastModified: 0 });
            }));
        }
    } catch (error) {
        if (error.kind !== "unreadable") throw error;
        // Else the page would go back to the phone's other task, and the words with it.
        await setTask("mod");
        job = run;
        return showUnreadable(error.name);
    }
    job = run;
    send(run);
}

// What /api/mod/begin takes.
async function modBody(run) {
    const utf8 = new TextEncoder();
    const lines = [...run.list].map(([path, file]) => path + "\t" + file.size + "\t" + Math.floor(file.lastModified));
    lines.push(...run.data.map((path) => path + "/\t0\t0"), ...[...run.same].map((path) => "=" + path),
        ...[...run.different].map((path) => "!" + path));
    const list = utf8.encode(lines.map((line) => line + "\n").join(""));
    if (!run.ini) return new Blob([list]);
    const head = utf8.encode("\n" + run.ini + "\n");
    // Room is kept for all that can still be compared, so that no later round has to leave the text out.
    const later = [...run.list.keys()].filter((path) => isMpq(path) && !run.same.has(path) && !run.different.has(path));
    const room = kMaxModList - list.length - head.length - utf8.encode(later.join("==")).length - 2;
    const file = run.list.get(run.ini);
    const text = file.size <= room ? await file.arrayBuffer().catch(() => "") : "";
    return new Blob([list, head, text]);
}

async function isSame(file, { tail, crc }) {
    if (!(tail > 0 && tail <= file.size)) return false;
    try {
        return crc32(new Uint8Array(await file.slice(file.size - tail).arrayBuffer())) === crc >>> 0;
    } catch {
        return false;
    }
}

// Asks until the phone has decided, and gives its last answer.
async function beginMod(run) {
    for (;;) {
        const body = await modBody(run);
        const { status, answer } = await request("POST", "/api/mod/begin", body, "json", kSettleMs);
        if (status !== 200 || answer.state) return { status, answer };
        const open = (Array.isArray(answer.compare) ? answer.compare : []).filter(({ path }) =>
            run.list.has(path) && !run.same.has(path) && !run.different.has(path));
        for (const each of open) {
            const same = await isSame(run.list.get(each.path), each);
            (same ? run.same : run.different).add(each.path);
        }
        if (open.length) continue;
        if (!run.list.has(answer.ini) || run.ini === answer.ini) throw new Failure("refused");
        run.ini = answer.ini;
    }
}

function beginGame(run) {
    const list = [...run.files].filter(([name]) => !run.bad.has(name)).map(([name, file]) =>
        name + " " + file.size + " " + Math.floor(file.lastModified) + "\n").join("");
    return request("POST", "/api/begin", list, "json", kSettleMs);
}

// The phone's words, where it takes nothing of the mod.
function refusedMod(words, warn) {
    job = null;
    showMod(words, warn);
    return true;
}

// ---- Sending ----

const crcTable = Uint32Array.from({ length: 256 }, (_, n) => {
    for (let bit = 0; bit < 8; bit++) n = n & 1 ? (n >>> 1) ^ 0xEDB88320 : n >>> 1;
    return n;
});

function crc32(bytes) {
    let crc = 0xFFFFFFFF;
    for (let i = 0; i < bytes.length; i++) crc = crcTable[(crc ^ bytes[i]) & 255] ^ (crc >>> 8);
    return (crc ^ 0xFFFFFFFF) >>> 0;
}

async function readBytes(name, blob) {
    try {
        return new Uint8Array(await blob.arrayBuffer());
    } catch {
        throw new Failure("unreadable", name);
    }
}

// Where to go on in a file: the phone's offset, or 0 when what it has is of another file.
async function startOffset(name, file, plan) {
    const { offset = 0, tail = 0, crc = 0 } = plan;
    if (offset <= 0 || offset >= file.size || tail <= 0 || tail > offset) return 0;
    return crc32(await readBytes(name, file.slice(offset - tail, offset))) === crc >>> 0 ? offset : 0;
}

async function send(run) {
    run.active = true;
    run.begun = false;
    run.samples = [];
    put("send-lost", "");
    put("send-note", run.notes.join(" "));
    $("send-label").textContent = "";
    $("send-count").textContent = "";
    $("send-bytes").textContent = "";
    $("send-speed").textContent = "";
    show("send");
    run.failures = 0;
    try {
        while (!await attempt(run)) {
            run.failures++;
            run.samples = [];
            put("send-speed", "");
            put("send-lost", "Connection lost. Trying again…");
            await wait(Math.min(5000, 500 * 2 ** (run.failures - 1)));
        }
    } catch (error) {
        run.active = false;
        if (error.kind === "unreadable") showUnreadable(error.name);
        else {
            if (error.kind !== "token") job = null;
            fail(error);
        }
    }
    run.active = false;
}

// One go at everything that is left. False when the connection broke.
async function attempt(run) {
    try {
        if (!run.begun && !await setTask(run.mod ? "mod" : "game")) return false;
        // After a break "waiting" means Cancel on the phone: begin would start the copy again against it.
        if (run.failures && run.begun) {
            const now = await readStatus();
            if (isOver(run, now)) return true;
            if (/^(mod)?waiting$/.test(now.state)) return stopped(run);
        }
        const { status, answer } = await (run.mod ? beginMod(run) : beginGame(run));
        if (status === 507) return noSpace(run, answer);
        if (status >= 500) return false;
        if (status === 409 && answer.error === "task") return stopped(run);
        if (run.mod && status === 413) return refusedMod({}, answer.text);
        if (run.mod && status === 409) return refusedMod({}, "Finish adding the other mod on your phone first.");
        if (run.mod && status === 200 && !answer.files) return refusedMod(answer);
        if (status !== 200 || !Array.isArray(answer.files)) throw new Failure("refused");
        if (run.mod) {
            run.bad.clear();
            run.files = new Map(answer.files.map(({ name, path }) => [name, run.list.get(path)]));
            if ([...run.files.values()].includes(undefined)) throw new Failure("refused");
        }
        const names = [...run.files.keys()].filter((name) => !run.bad.has(name));
        run.begun = true;
        const plans = new Map(answer.files.map((plan) => [plan.name, plan]));
        run.sent = new Map(names.map((name) => {
            const plan = plans.get(name) || {};
            return [name, plan.skip ? run.files.get(name).size : plan.offset || 0];
        }));
        // A patch that is asked about, or that the phone has a better one of, is not sent and does not count.
        run.aside = new Set(names.filter((name) => (plans.get(name) || {}).foreign || (plans.get(name) || {}).kept));
        run.finished = new Set(names.filter((name) => !run.aside.has(name) && (plans.get(name) || {}).skip));
        // The patch goes last: once it is asked about, no break in another file can make this send it again.
        const isPatch = (name) => name === "patch_d2";
        for (const name of [...names.filter((name) => !isPatch(name)), ...names.filter(isPatch)]) {
            if (run.finished.has(name) || run.aside.has(name)) continue;
            const outcome = await sendFile(run, name, plans.get(name) || {});
            if (outcome === "cancelled") return isOver(run, await readStatus()) || stopped(run);
            if (outcome.space) return noSpace(run, outcome.space);
        }
        const last = await readStatus();
        put("send-lost", "");
        run.active = false;
        if (last.state === "foreignpatch") {
            askPatch(run, last);
            return true;
        }
        job = null;
        showStatus(last, run.notes.join(" "));
        return true;
    } catch (error) {
        if (error.kind === "lost") return false;
        throw error;
    }
}

// The mod was finished, and only the last answer got lost. To begin again could throw it away.
function isOver(run, status) {
    if (!run.mod || !["modfound", "modnone"].includes(status.state)) return false;
    run.active = false;
    job = null;
    showStatus(status);
    return true;
}

async function sendFile(run, name, plan) {
    const file = run.files.get(name);
    let offset = await startOffset(name, file, plan);
    progress(run, name, offset);
    for (;;) {
        const blob = file.slice(offset, offset + kMaxChunk);
        let result;
        try {
            const isLast = offset + blob.size === file.size;
            const path = run.mod ? "/api/mod/chunk" : "/api/chunk";
            result = await sendChunk(path, name, offset, blob, isLast, (loaded) => {
                put("send-lost", "");
                progress(run, name, offset + loaded);
            });
        } catch (error) {
            // The browser reports a file it can't read as a network error too.
            if (error.kind === "lost") await readBytes(name, file.slice(offset, offset + 1));
            throw error;
        }
        const { status, answer } = result;
        if (status === 200) {
            run.failures = 0;
            if (answer.done) {
                run.finished.add(name);
                progress(run, name, file.size);
                return "done";
            }
            if (!(answer.offset > offset && answer.offset < file.size)) throw new Failure("lost");
            offset = answer.offset;
        } else if (status === 409 && answer.error === "offset") {
            const next = answer.offset;
            // In place already: only the answer to its last piece was lost.
            if (next === file.size) {
                run.finished.add(name);
                progress(run, name, next);
                return "done";
            }
            if (next === offset || !(next >= 0 && next < file.size)) throw new Failure("lost");
            offset = next;
        } else if (status === 409 && answer.error === "foreign") {
            run.failures = 0;
            run.aside.add(name);
            progress(run, name, 0);
            return "foreign";
        } else if (status === 409) {
            return "cancelled";
        } else if (status === 422 || (status === 500 && answer.error === "write")) {
            run.bad.add(name);
            progress(run, name, file.size);
            return "bad";
        } else if (status === 507) {
            return { space: answer };
        } else {
            throw new Failure(status >= 500 ? "lost" : "refused");
        }
        progress(run, name, offset);
    }
}

function stopped(run) {
    run.active = false;
    showStop("Stopped on the phone", "What came in is kept. Continue goes on from there.", "Continue", () => {
        run.bad.clear();
        send(run);
    });
    return true;
}

function noSpace(run, { need = 0, free = 0 }) {
    run.active = false;
    showStop("There is not enough room on your phone", "The files need " + amount(need, Math.ceil) + ", and " +
        amount(free, Math.floor) +
        " is free. Make room on your phone, then try again.", "Try again", () => send(run));
    return true;
}

function progress(run, name, bytes) {
    run.sent.set(name, bytes);
    let sum = 0, total = 0;
    for (const [each, file] of run.files) {
        if (run.aside.has(each)) continue;
        total += file.size;
        sum += run.bad.has(each) ? file.size : run.sent.get(each) || 0;
    }
    const label = (files.find((file) => file.name === name) || {}).label || fileName(name);
    const percent = total ? Math.floor(100 * sum / total) : 0;
    $("send-label").textContent = label;
    $("send-count").textContent = (run.finished.size + run.bad.size) + " of " +
        (run.files.size - run.aside.size) + " files";
    $("send-bytes").textContent = amount(sum, Math.round, total >= 1e9).split(" ")[0] + " of " + amount(total);
    $("send-bar").style.width = percent + "%";
    $("send-track").setAttribute("aria-valuenow", percent);
    document.title = percent + "% – D2Pocket";
    speed(run, sum, total - sum);
    const step = label + ", " + Math.floor(percent / 10) * 10 + " percent";
    if (run.spoken !== step) say(run.spoken = step);
}

// Shown only while the last seconds and the last ten agree, and changed once a second.
function speed(run, sum, left) {
    const now = performance.now();
    const samples = run.samples;
    const last = samples[samples.length - 1];
    if (last && now - last.now < 1000) return;
    samples.push({ now, sum });
    if (samples.length > 11) samples.shift();
    if (samples.length < 5) return;
    const rate = (from) => 1000 * (sum - from.sum) / (now - from.now);
    const long = rate(samples[0]), short = rate(samples[samples.length - 4]);
    if (!(long > 0 && short > long / 2 && short < long * 2)) return put("send-speed", "");
    const minutes = Math.round(left / long / 60);
    const time = minutes < 1 ? "less than a minute" :
        minutes === 1 ? "about 1 minute" : "about " + minutes + " minutes";
    put("send-speed", (long / 1e6).toFixed(long < 1e7 ? 1 : 0) + " MB/s, " + time + " left");
}

function say(text) {
    $("spoken").textContent = text;
}

window.addEventListener("beforeunload", (event) => {
    if (!job || !job.active) return;
    event.preventDefault();
    event.returnValue = "";
});

// ---- Characters ----

// The game that the characters are of.
const chosenGame = () => games.find((game) => game.id === $("game").value) || games[0] || { id: "", name: "Diablo II" };

// The list to pick from is there only when there is a mod.
function takeGames(list) {
    const news = JSON.stringify(list) !== JSON.stringify(games);
    const before = chosenGame().id;
    games = list;
    if (!news) return;
    $("game").replaceChildren(...games.map((game) => new Option(game.name, game.id)));
    $("game").value = games.some((game) => game.id === before) ? before : "";
    $("game-row").hidden = games.length < 2;
    if (chosenGame().id !== before) loadCharacters();
}

$("game").onchange = () => {
    $("results").replaceChildren();
    put("backup-note", "");
    loadCharacters();
};

// each: with a download for every one, as while there is a problem.
async function loadCharacters(each = false) {
    const { id } = chosenGame();
    try {
        const { status, answer } = await request("GET", "/api/characters" + (id ? "?g=" + id : ""));
        if (chosenGame().id !== id) return;
        if (status !== 200 || !Array.isArray(answer.characters)) return;
        const list = answer.characters;
        $("list").replaceChildren(...list.map((character) => {
            const row = document.createElement("li");
            const words = [character.name, character.class, "Level " + character.level];
            if (character.hardcore) words.push("Hardcore");
            row.append(...words.map((word, i) => {
                const part = document.createElement(i ? "span" : "b");
                part.textContent = word;
                return part;
            }));
            if (answer.problem || each === true) {
                const button = document.createElement("button");
                button.type = "button";
                button.textContent = "Download";
                button.setAttribute("aria-label", "Download " + character.name);
                button.onclick = () => download(button, character.name);
                row.append(button);
            }
            if (character.note) {
                const note = document.createElement("span");
                note.className = "warn";
                note.textContent = character.note;
                row.append(note);
            }
            return row;
        }));
        // The phone can hold characters that it can't list; the backup has them all.
        const others = Math.max(0, (answer.files || 0) - list.length);
        const them = others + (list.length ? " more" : "") + (others === 1 ? " character" : " characters");
        put("more", others ? them + " can’t be shown here. “Download all” has every one." : "");
        put("problem", answer.problem ? answer.problem +
            (list.length ? " Until then you can download the characters one by one." : "") : "");
        $("none").hidden = list.length + others > 0;
        $("list").hidden = !list.length;
        $("backup").hidden = Boolean(answer.problem) || !(list.length + others || answer.stash);
        listed = view !== "pin";
        showCharacters();
)PAGE"
#if D2_WIFI_PLAY
    R"PAGE(        await loadKept();
)PAGE"
#endif
    R"PAGE(    } catch (error) {
        // Without a list the part stays as it is; the game files matter more.
        if (error.kind === "token") fail(error);
    }
}

)PAGE"
#if D2_WIFI_PLAY
    R"PAGE(async function loadKept() {
    const kAside = "/api/aside/delete";
    const { status, answer } = await request("GET", "/api/kept");
    if (status !== 200) return;
    const row = (text, ...actions) => {
        const li = document.createElement("li");
        const words = document.createElement("span");
        words.textContent = text;
        li.append(words, ...actions.map(([title, go]) => {
            const button = document.createElement("button");
            button.type = "button";
            button.textContent = title;
            button.setAttribute("aria-label", title + ": " + text);
            button.onclick = async () => {
                button.disabled = true;
                try {
                    await go();
                } catch (error) {
                    fail(error);
                }
                button.disabled = false;
            };
            return button;
        }));
        return li;
    };
    const askDelete = (path, id, text, ask) => question(text, ask, "Delete", "Keep it", async () => {
        const done = await request("POST", path + "?k=" + id);
        result(done.status === 200 ? "The save was deleted." : done.answer.text || kKeptNotTaken);
        await loadCharacters();
    }, () => {});
    const remove = (path, { id, text, ask }) => ["Delete", () => askDelete(path, id, text, ask)];
    const bringBack = (from, { id, text, restore }) => ["Bring back", async () => {
        const path = from + "?k=" + id + "&r=";
        const asked = await request("POST", path + 0);
        if (asked.status !== 200) {
            result(asked.answer.text || kKeptNotTaken);
            return await loadCharacters();
        }
        question(text, [restore, ...asked.answer.notes], "Bring back", "Leave as is", async () => {
            const done = await request("POST", path + 1, undefined, "json", kRestoreMs);
            result(done.answer.text || kKeptNotTaken);
            await loadCharacters();
            if (done.answer.delete) askDelete(kAside, id, text, done.answer.delete);
        }, () => {});
    }];
    $("kept-list").replaceChildren(...answer.kept.map((one) => row(one.text, remove("/api/kept/delete", one))));
    $("aside-list").replaceChildren(...answer.aside.map((one) => row(one.text,
        ...(one.restore ? [bringBack("/api/aside", one)] : []), remove(kAside, one))));
    const fetchCopy = ({ id, file }) => ["Download", async () => {
        const got = await request("GET", "/api/copy/file?k=" + id, undefined, "blob", 120000);
        if (got.status === 200) return keepFile(got.answer, file);
        result(got.answer.text || kKeptNotTaken);
        await loadCharacters();
    }];
    $("copies-list").replaceChildren(...answer.copies.map((one) => row(one.text,
        ...(one.restore ? [bringBack("/api/copy", one), fetchCopy(one)] : []))));
    put("copies-older", answer.older || "");
    put("kept-problem", answer.problem || "");
    $("kept-about").hidden = $("kept-list").hidden = !answer.kept.length;
    $("aside-list").hidden = !answer.aside.length;
    $("copies-title").hidden = $("copies-about").hidden = $("copies-list").hidden = !answer.copies.length;
    $("kept-title").hidden = !(answer.problem || answer.kept.length || answer.aside.length);
    $("kept").hidden = $("kept-title").hidden && !answer.copies.length;
}
const kKeptNotTaken = "Your phone did not do it. Load the page again.";

)PAGE"
#endif
    R"PAGE($("backup").onclick = () => download($("backup"));

function keepFile(blob, name) {
    const link = document.createElement("a");
    link.href = URL.createObjectURL(blob);
    link.download = name;
    document.body.append(link);
    link.click();
    link.remove();
    setTimeout(() => URL.revokeObjectURL(link.href), 60000);
}

// One character, or all with the shared stash.
async function download(button, character = "") {
    const { id, name } = chosenGame();
    button.disabled = true;
    put("backup-note", "");
    try {
        const query = [...(character ? ["n=" + character] : []), ...(id ? ["g=" + id] : [])].join("&");
        const path = "/api/backup" + (query ? "?" + query : "");
        const { status, answer, stash } = await request("GET", path, undefined, "blob", 120000);
        if (status === 409 && answer.error === "unfinished") {
            button.disabled = false;
            return await loadCharacters();
        }
        if (status === 409 && answer.text) {
            put("backup-note", answer.text);
            button.disabled = false;
            return await loadCharacters(true);
        }
        if (status !== 200) throw new Failure("refused");
        if (stash === "damaged") put("backup-note", "The shared stash on your phone is damaged or can’t be read. It is in the backup as it is, and can’t be restored from it.");
        const day = new Date();
        const two = (n) => String(n).padStart(2, "0");
        const date = day.getFullYear() + "-" + two(day.getMonth() + 1) + "-" + two(day.getDate());
        keepFile(answer, name.replace(/[\\/:*?"<>|]/g, "_") + " " + (character || "characters") + " " + date + ".zip");
    } catch (error) {
        if (error.kind === "token") fail(error);
        else put("backup-note", "The download did not work. Try again.");
    }
    button.disabled = false;
}

const isSave = (name) => kSaveTypes.includes(name.split(".").pop().toLowerCase()) && name.lastIndexOf(".") > 0;
const isZip = (name) => /\.zip$/i.test(name);

function result(text) {
    const row = document.createElement("li");
    row.textContent = text;
    $("results").append(row);
}

// What d2pocket.txt in a backup says. Keys that this page does not know are passed over.
function readLabel(text) {
    const of = (key) => (new RegExp("^" + key + "=(.*)$", "m").exec(text) || ["", ""])[1].trim();
    return { app: of("App"), game: of("Game"), patch: of("PatchSha"),
        stash: of("StashSoftcore") || of("StashHardcore") };
}

// What to do with a backup that goes into this game: "" (take it), or {no: why not} or {ask: the question}.
// hasStash: there is one in it, which only a backup of the same version can bring back.
function judgeZip(label, game, hasMods, hasStash) {
    const without = hasStash ? " The shared stash in it is left out." : "";
    if (!label) return hasMods ? { ask: "Bring these into " + game.name + "?" + without } : "";
    if (label.patch ? label.patch === game.patch : !game.patch && label.game === game.name) return "";
    const from = label.game || "another game";
    const isMods = label.patch || label.game !== "Diablo II";
    // Its mod may have been removed and added again in another version, and this may be the only copy.
    if (game.id && label.app === kThisApp && isMods) {
        return { ask: "This backup is from " + from + ", perhaps another version. Bring its characters into " + game.name + "?" + without };
    }
    return { no: "is from " + from + ", not from " + game.name + ", so nothing was taken from it." };
}

// The entries of a zip as {dir, name, open}, and its label if it has one. Throws a sentence for the player.
function readZip(bytes) {
    const damaged = "is not a zip that this page can read.";
    const zip = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
    let end = bytes.length - 22;
    const lowest = Math.max(0, end - 65535);
    while (end >= lowest && zip.getUint32(end, true) !== 0x06054B50) end--;
    if (end < lowest) throw damaged;
    const count = zip.getUint16(end + 10, true);
    let at = zip.getUint32(end + 16, true);
    const found = [];
    let label = null, holdsStash = false;
    for (let i = 0; i < count; i++) {
        if (at + 46 > end || zip.getUint32(at, true) !== 0x02014B50) throw damaged;
        const flags = zip.getUint16(at + 8, true), method = zip.getUint16(at + 10, true);
        const crc = zip.getUint32(at + 16, true), packed = zip.getUint32(at + 20, true);
        const size = zip.getUint32(at + 24, true), nameSize = zip.getUint16(at + 28, true);
        const more = zip.getUint16(at + 30, true) + zip.getUint16(at + 32, true);
        const local = zip.getUint32(at + 42, true);
        if (at + 46 + nameSize + more > end) throw damaged;
        const path = new TextDecoder().decode(bytes.subarray(at + 46, at + 46 + nameSize)).split(/[\\/]/);
        at += 46 + nameSize + more;
        const name = path.pop();
        const isLabel = name === kLabelFile && !path.length;
        holdsStash ||= kStashNames.includes(name);
        if (!isSave(name) && !isLabel) continue;
        if (method !== 0 || flags & 1 || packed !== size) {
            throw "is compressed. Unzip it first, then drag in the files.";
        }
        if (local + 30 > end || zip.getUint32(local, true) !== 0x04034B50) throw damaged;
        const start = local + 30 + zip.getUint16(local + 26, true) + zip.getUint16(local + 28, true);
        if (start + size > end) throw damaged;
        const data = bytes.subarray(start, start + size);
        if (crc32(data) !== crc) throw "is damaged.";
        if (isLabel) label = readLabel(new TextDecoder().decode(data));
        else found.push({ dir: path.join("/"), name, open: async () => new Blob([data]) });
    }
    // One that says "none" can still put a stash away; the phone knows.
    return { entries: found, label, holdsStash, hasStash: holdsStash || Boolean(label && label.stash) };
}

let saveBusy = false;

async function takeSaves(source) {
    if (saveBusy || $("characters").hidden) return;
    const game = chosenGame();
    saveBusy = true;
    $("save-choose").disabled = true;
    $("results").replaceChildren();
    try {
        const all = await walk(source, () => true, 1);
        const saves = all.filter((file) => isSave(file.name));
        const zips = all.filter((file) => isZip(file.name));
        for (const zip of zips) {
            try {
                const file = await zip.open();
                if (file.size > kMaxForeignZip) throw "is too large for a zip from this page.";
                const { entries, label, holdsStash, hasStash } = readZip(new Uint8Array(await file.arrayBuffer()));
                if (!entries.length && !hasStash) throw "has no characters in it.";
                const verdict = judgeZip(label, game, games.length > 1, holdsStash);
                if (verdict.no) throw verdict.no;
                const known = Boolean(label) && label.app === kThisApp;
                if (verdict.ask) question(zip.name, zip.name + ": " + verdict.ask, "Bring them in", "Leave them out",
                    () => importSaves(entries, game, known), () => result(zip.name + " was left out."));
                else if (!(known && hasStash && await askRestore(zip.name, file, entries, game))) {
                    if (entries.length) await importSaves(entries, game, known);
                }
            } catch (why) {
                if (why instanceof Failure) throw why;
                result(zip.name + " " + (typeof why === "string" ? why : "can’t be read."));
            }
        }
        const others = all.filter((file) => !isSave(file.name) && !isZip(file.name));
        if (others.length === 1) result(others[0].name + " is not a save file, so it was left out.");
        else if (others.length) result(others.length + " other files are not save files, so they were left out.");
        else if (!all.length) result("There are no save files in that folder.");

        await importSaves(saves, game, false);
    } catch (error) {
        fail(error);
    }
    saveBusy = false;
    $("save-choose").disabled = false;
}

// Whether the zip is dealt with: asked about, or refused. False: only its characters matter.
async function askRestore(name, file, entries, game) {
    const path = "/api/restore?r=", id = game.id ? "&g=" + game.id : "";
    const only = { title: "Only characters", go: () => importSaves(entries, game, true) };
    const leave = { title: "Leave it out", go: () => result(name + " was left out.") };
    if (file.size > kMaxZip) {
        choices(name, [name + " is too large to be restored as a whole. Its characters can go in one by one, without the shared stash."],
            [only, leave]);
        return true;
    }
    const { status, answer } = await request("POST", path + 0 + id, file, "json", kRestoreMs);
    if (status === 200 && answer.nothing) return false;
    if (status === 200) {
        const whole = { title: "Characters and shared stash", text: answer.whole, notes: answer.notes, go: async () => {
            const done = await request("POST", path + 1 + id, file, "json", kRestoreMs);
            result(done.answer.text || "Your phone did not take the backup.");
            await loadCharacters();
        } };
        choices(name, [name + ": what do you want to bring back?",
            "Use “Download all” first if you want to keep what is on your phone now."], [whole, ...(entries.length ? [{ ...only, text: answer.only }] : [leave])]);
    } else if (status === 422 && answer.characters && entries.length) {
        choices(name, [answer.text, "Its characters can still go in one by one. The shared stash on your phone stays as it is."], [only, leave]);
    } else if (status === 404) {
        result(game.name + " is not on your phone any more.");
        await readStatus();
    } else {
        result(name + ": " + (answer.text || "your phone did not take it."));
        if (answer.error === "unfinished") await loadCharacters();
    }
    return true;
}

// known: a backup of this app's own, so it did not come from the app that has only the one mod.
async function importSaves(saves, game, known) {
    const groups = new Map();
    for (const file of saves) {
        const dot = file.name.lastIndexOf(".");
        const base = file.name.slice(0, dot), type = file.name.slice(dot + 1).toLowerCase();
        const key = file.dir + "/" + base.toLowerCase();
        if (!groups.has(key)) groups.set(key, { name: base, files: new Map() });
        const group = groups.get(key);
        if (type === "d2s") group.name = base;
        if (!group.files.has(type)) group.files.set(type, file);
    }
    let taken = false;
    for (const group of groups.values()) {
        const outcome = await takeCharacter(group, game);
        if (outcome === "stop") break;
        taken ||= outcome === "taken";
    }
    if (taken && !known && game.id && game.patch === kOldAppPatch) {
        result("Open each of these once on your phone, and compare the list with the old app, before you remove it.");
    }
    if (groups.size) await loadCharacters();
}

// "taken" (or asked about), "stop" when no other one can go in either.
async function takeCharacter({ name, files: parts }, game) {
    if (!parts.has("d2s")) return result(name + ": " + name + ".d2s is not there, so it was left out.");
    let body;
    try {
        const types = kSaveTypes.filter((type) => parts.has(type));
        const data = [];
        for (const type of types) data.push(await (await parts.get(type).open()).arrayBuffer());
        const head = types.map((type, i) => type + " " + data[i].byteLength + "\n").join("") + "\n";
        body = new Blob([head, ...data]);
    } catch {
        return result(name + ": your PC can’t read its files.");
    }
    if (body.size > kMaxCharacterBody) return result(name + ": the files are too large for a character.");
    return sendCharacter(name, body, game, false);
}

async function sendCharacter(name, body, game, replace) {
    let status, answer;
    try {
        ({ status, answer } = await request("POST",
            "/api/character?n=" + encodeURIComponent(name) + "&r=" + (replace ? 1 : 0) +
            (game.id ? "&g=" + game.id : ""), body));
    } catch (error) {
        if (error.kind === "token") throw error;
        return result(name + ": the connection was lost. Send it again.");
    }
    if (status === 200) {
        result(name + (answer.kept ? " was replaced. The old one is kept inside D2Pocket, where a file manager or a cable can’t get to it." : " was added."));
        return "taken";
    } else if (status === 409 && answer.error === "exists" && !replace) {
        ask(name, body, game, answer.text);
        return "taken";
    } else if (status === 409 && (answer.error === "playfirst" || answer.error === "unfinished")) {
        result(answer.text);
        return "stop";
    } else if (status === 404) {
        result(game.name + " is not on your phone any more.");
        await readStatus();
        return "stop";
    } else if (status === 507) {
        result(name + ": there is not enough room on your phone.");
    } else if (status === 422) {
        const kind = game.id ? "character of " + game.name : "Diablo II character";
        result(name + " is damaged or not a " + kind + ", so it was refused.");
    } else {
        result(name + ": " + (answer.text || "your phone did not take it."));
    }
}

// newer: what the phone knows of a newer one elsewhere, if anything.
function ask(name, body, game, newer) {
    const where = games.length > 1 ? " in " + game.name : "";
    question(name, [name + " is already on your phone" + where +
        ". Replace it? The old one is kept inside D2Pocket, where a file manager or a cable can’t get to it. " +
        "Download it first if you may want it back.", ...(newer ? [newer] : [])], "Replace", "Keep the phone’s", async () => {
        await sendCharacter(name, body, game, true);
        await loadCharacters();
    }, () => result(name + " was skipped. The one on your phone stays."));
}

const question = (about, words, yesText, noText, onYes, onNo) =>
    choices(about, [words].flat(), [{ title: yesText, go: onYes }, { title: noText, go: onNo }]);

// Equal buttons, each with what it does under it when that has to be said. None is the default.
function choices(about, words, list) {
    const box = document.createElement("div");
    const line = (text) => {
        const p = document.createElement("p");
        p.textContent = text;
        return p;
    };
    const alert = document.createElement("div");
    box.className = "ask";
    box.setAttribute("role", "group");
    box.setAttribute("aria-label", about);
    alert.setAttribute("role", "alert");
    const buttons = list.map(({ title, go }) => {
        const button = document.createElement("button");
        button.type = "button";
        button.textContent = title;
        button.onclick = async () => {
            for (const each of buttons) each.disabled = true;
            try {
                await go();
            } catch (error) {
                fail(error);
            }
            box.remove();
            ($("questions").querySelector("button") || $("save-choose")).focus();
        };
        return button;
    });
    const plain = list.every(({ text }) => !text);
    box.append(alert, ...(plain ? buttons : list.map(({ text, notes = [] }, i) => {
        const part = document.createElement("div");
        part.className = "choice";
        part.append(buttons[i], ...[text, ...notes].filter(Boolean).map(line));
        return part;
    })));
    $("questions").append(box);
    alert.append(...words.map(line));
}

// ---- Choosing and dropping ----

function chooser(button, input, take) {
    $(button).onclick = () => $(input).click();
    $(input).onchange = () => {
        const found = fromList($(input).files);
        $(input).value = "";
        if (found.files.length || found.data.length) take(found);
    };
}
chooser("game-choose", "game-input", takeFiles);
chooser("mod-choose", "mod-input", takeFiles);
chooser("mod-choose-file", "mod-input-file", takeFiles);
chooser("save-choose", "save-input", takeSaves);

// The drop area under the pointer, or the only one that can take something; null for none.
function dropArea(event) {
    if (view === "pin") return null;
    if (event.target instanceof Element && event.target.closest("#characters")) return $("save-drop");
    return view === "mod" ? $("mod-drop") : view === "choose" || view === "done" ? $("game-drop") : null;
}

function mark(area) {
    for (const each of [$("game-drop"), $("mod-drop"), $("save-drop")]) each.classList.toggle("over", each === area);
}

// On the whole window: a file that lands beside the areas must not make the browser open it.
for (const type of ["dragenter", "dragover"]) {
    window.addEventListener(type, (event) => {
        event.preventDefault();
        const area = dropArea(event);
        if (event.dataTransfer) event.dataTransfer.dropEffect = area ? "copy" : "none";
        mark(area);
    });
}
window.addEventListener("dragleave", (event) => {
    if (!event.relatedTarget) mark(null);
});
window.addEventListener("drop", (event) => {
    event.preventDefault();
    mark(null);
    const area = dropArea(event);
    if (!area || !event.dataTransfer) return;
    const source = dropped(event.dataTransfer);
    const names = [...source.entries, ...source.files].map((file) => file.name);
    if (!names.length) return;
    const onlySaves = !source.entries.some((entry) => entry.isDirectory) &&
        names.every((name) => isSave(name) || isZip(name));
    if (area === $("save-drop") || (onlySaves && !$("characters").hidden)) takeSaves(source);
    else takeFiles(source);
});

if (token) enter();
else askPin("");
</script>
</body>
</html>
)PAGE";

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
