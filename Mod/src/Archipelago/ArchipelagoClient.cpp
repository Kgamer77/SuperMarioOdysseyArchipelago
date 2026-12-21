#include "Archipelago/ArchipelagoClient.hpp"

#include "nn/os.h"
#include "nn/socket.h"

#include "sead/heap/seadHeapMgr.h"
#include "sead/prim/seadSafeString.h"

#include "al/Library/Memory/HeapUtil.h"
#include "al/Library/Scene/SceneUtil.h"

#include "helpers.hpp"
#include "hk/svc/api.h"

#include "Archipelago/ArchipelagoSocket.h"
#include "Archipelago/WebSocketDataFrameFactory.h"
#include "Multiplayer/MpDebugLog.h"

SEAD_SINGLETON_DISPOSER_IMPL(ArchipelagoClient)

ArchipelagoClient::ArchipelagoClient() {
    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);

    mReadThread = new al::AsyncFunctorThread("ArchipelagoClientReadThread", al::FunctorV0M(this, &ArchipelagoClient::readFunc), 0,
        16_KB, sead::CoreId::cMain);

    mStartThread = new al::AsyncFunctorThread("ArchipelagoClientStartThread", al::FunctorV0M(this, &ArchipelagoClient::startConnection), 0,
        16_KB, sead::CoreId::cMain);

    mWebSocket = new WebSocketClient();
}

void ArchipelagoClient::init(const al::LayoutInitInfo& initInfo, GameDataHolderAccessor holder) {
    {
        sead::ScopedCurrentHeapSetter setter(al::getSequenceHeap());
        // If connect status ends up being used init here as well as other icons...
    }

    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);

    mHolder = holder;

    // Connection will gated behind the Archipelago button on the title screen
    // similar to the normal SMOO client to keep consistency in the project.

    // startThread doesn't run here to prevent the same incorrect state
    // of the thread when initializing it without an ip.
}

ArchipelagoClient* ArchipelagoClient::get() {
    return sInstance;
}

bool ArchipelagoClient::startThread() {
    if (mReadThread->isDone()) {
        mReadThread->start();
        hk::diag::logLine("Archipelago Read Thread started successfully.");
        return true;
    } else {
        hk::diag::logLine("Archipelago Read Thread has already started or other unknown reason.");
        return false;
    }
}

bool ArchipelagoClient::isThreadDone() { return sInstance ? sInstance->mReadThread->isDone() : true; }

bool ArchipelagoClient::initConnection() {
    if (mStartThread->isDone()) {
        mStartThread->start();
        hk::diag::logLine("Archipelago Start Thread started successfully.");
        return true;
    } else {
        hk::diag::logLine("Archipelago Start Thread has already started or other unknown reason.");
        return false;
    }
    // startConnection();
}

bool ArchipelagoClient::startConnection() {
    hk::diag::logLine("Archipelago attempt startConnection");

    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);
    hk::diag::logLine("Archipelago post heap switch");

    mWebSocket->init(mServerHost.c_str(), mPort);
    hk::diag::logLine("Archipelago Post websocket init");

    // Wait until web socket is initialized and open
    while (mWebSocket->getWebSocketClientState() != WebSocketClient::OPEN) {
        hk::diag::logLine("Log state: %s", getSocketStateString());
        nn::os::YieldThread();
        nn::os::SleepThread(nn::TimeSpan::FromMilliSeconds(100));
    }

    startThread();
    return true;
}

void ArchipelagoClient::restartConnection() {
    sInstance->mWebSocket->signalReset();
}

void ArchipelagoClient::disconnect() {
    if (!sInstance)
        return;

    if (!sInstance->mWebSocket->isConnected() && sInstance->mServerHost.empty())
        return; // Not connected or connection already dropped.

    hk::diag::logLine("ArchipelagoClient::disconnect: dropping websocket connection.");

    sInstance->mServerHost.clear();
    sInstance->mWebSocket->closeSocket();
}

const char* ArchipelagoClient::getSocketStateString() {
    if (!sInstance)
        return "Not intialized";

    switch (sInstance->mWebSocket->getWebSocketClientState()) {
    case WebSocketClient::CLOSED:
        return "WebSocket Closed";

    case WebSocketClient::CONNECTING:
        return "Web Socket Connecting";

    case WebSocketClient::INIT:
        return "Web Socket Initializing";

    case WebSocketClient::WAIT:
        return "WebSocket Waiting";

    case WebSocketClient::RECONNECT:
        return "WebSocket Reconnecting";

    case WebSocketClient::OPEN:
        return "WebSocket Open";

    default:
        return "Unknown State";
    }
}

void ArchipelagoClient::sendMessage(string msg) {
    if (!sInstance || !sInstance->mWebSocket || !isSocketOpen())
        return;

    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);

    // Change WebSocketDataFrame initializer to peroperly set payload data
    hk::diag::logLine("Sending frame to AP");

    WebSocketDataFrame::WebSocketPerMessageDeflate deflate = sInstance->mPerMessageDeflate ? WebSocketDataFrame::DeflateExtensionEnabled : WebSocketDataFrame::DeflateExtensionDisabled;
    WebSocketDataFrame* df = new (ArchipelagoSocket::sArchipelagoSocketHeap) WebSocketDataFrame(WebSocketDataFrame::FINAL, deflate, WebSocketDataFrame::MASKED, msg.size(), msg.c_str());

    if (sInstance->mWebSocket->queueDataFrame(df)) {
        hk::diag::logLine("Data Frame Queue Successful");
    }
}

void ArchipelagoClient::update() {
    if (!sInstance)
        return;

    WebSocketDataFrame::WebSocketPerMessageDeflate deflate = sInstance->mPerMessageDeflate ? WebSocketDataFrame::DeflateExtensionEnabled : WebSocketDataFrame::DeflateExtensionDisabled;

    // Run ping interval for web socket heartbeat
    // Payload for ping and pong frames is capped at 127 bytes
    // and is used to add a unique way of identifyfing the sent/received ping/pong
    // as the payload contents is equivalent for a ping/pong pair
    // when a ping farme is sent, expect a pong to be recieved before next ping
    // or the connection is guaranteed dead
    // Most libraries keep the ping interval independent of all other packet handling
    // though the ping timer can be reset on packet received since
    // receiving a new packet guarantees the connection is still alive.
    if (sInstance->mPingTimer <= 0) {
        WebSocketDataFrame* df = new WebSocketDataFrame(WebSocketDataFrame::FINAL,
            deflate, WebSocketDataFrame::PING,
            WebSocketDataFrame::MASKED, 0);
        sInstance->mWebSocket->queueDataFrame(df);
        sInstance->mWaitingPong = true;

        sInstance->resetPingTimer();
    }
    sInstance->mPingTimer -= 1;

    // Mostly for clearing different event queues and
    // guaranteeing the events recieved from archipelago
    // are handled and synced properly
    // though most of those events for recieving items
    // are handled in different places
    // as of this version due to the handling being from
    // the ap gamemode implementation
    // which mat be kept due to better
    // enforcing the Archipelago Server Lobby
    // is always correct rule regarding
    // both game and inventory state.
}

void ArchipelagoClient::readFunc() {
    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);

    hk::diag::logLine("Starting Arhcipelago Client Read Thread.");

    if (!mWebSocket->isConnected()) {

        hk::diag::logLine("Failed to connect to Archipelago.");
        mWebSocket->signalReset();
        hk::diag::logLine("Archipelago Read Thread ending.");
        return;
    }

    hk::diag::logLine("Init working frame.");
    DataFrameVector* workingFrame = new DataFrameVector();
    workingFrame->reserve(2048);

    hk::diag::logLine("Starting frame processor.");
    while (mWebSocket->isOpen()) {
        HK_ABORT_UNLESS(mWebSocket != nullptr, "ArchipelagoClient::mWebSocket was nullptr");
        WebSocketDataFrame* curFrame = mWebSocket->tryGetFrame();

        if (curFrame) {
            // check for close frames

            // check for pong frames
            if (mWaitingPong && curFrame->getOpcode() == WebSocketDataFrame::PONG)
                mWaitingPong = false;
            else if (curFrame->getOpcode() == WebSocketDataFrame::PING) {
                WebSocketDataFrame::WebSocketPerMessageDeflate deflate = sInstance->mPerMessageDeflate ? WebSocketDataFrame::DeflateExtensionEnabled : WebSocketDataFrame::DeflateExtensionDisabled;

                WebSocketDataFrame* df = new WebSocketDataFrame(WebSocketDataFrame::FINAL,
                    deflate, WebSocketDataFrame::PONG,
                    WebSocketDataFrame::MASKED, 0);
                sInstance->mWebSocket->queueDataFrame(df);
            }

            // Assume frame is Continue since FAIL would have closed the socket already
            // copy current payload data to another working frame
            // this way we can perform the deserialization on the full
            // non-fragmented payload since derserialization includes deflate
            // this is necessary.
            if (curFrame->getOpcode() == WebSocketDataFrame::TEXT || curFrame->getOpcode() == WebSocketDataFrame::BINARY || curFrame->getOpcode() == WebSocketDataFrame::CONTINUATION) {
                // Disable per message deflate if AP sends a non delfate frame
                if (mPerMessageDeflate && !curFrame->isDeflate()) {
                    mPerMessageDeflate = false;
                }
                hk::diag::logLine("Archipelago Read Thread Current Frame is Data.");
                // workingFrame.resize(curFrame->getPayloadSize());
                for (int i = 0; i < curFrame->getPayloadSize(); i++) {
                    workingFrame->push_back(curFrame->getData(i));
                    // hk::diag::log("Message Char: ");
                    // hk::diag::log("%s", static_cast<char>(curFrame->getData(i)));
                }
                // hk::diag::logLine("Got workingFrame cstr of length %d \"%s\"", workingFrame->size(), (const char*)workingFrame->data());

                // Only proceed to callback if callback is not null
                // and if the fragment is the final one for the message.
                if (curFrame->isFinal()) {

                    hk::diag::logLine("Archipelago Read Thread Start deserialize.");
                    curFrame->setPayload(workingFrame->size());
                    for (int i = 0; i < workingFrame->size(); i++) {
                        curFrame->setData(i, workingFrame->at(i));
                    }

                    string value;
                    int frameSize = 0;
                    if (curFrame->isDeflate())
                        curFrame->decompressPayload();

                    value = (const char*)curFrame->getPayload();
                    frameSize = curFrame->getPayloadSize();
                    hk::diag::logLine("Archipelago Read Thread deserialze complete.");
                    // hk::diag::logLine("Payload conetents:");
                    // int slice = 0;
                    // while (slice < frameSize) {
                    //     if (slice + 250 < frameSize) {
                    //         hk::diag::logLine(value.substr(slice, slice + 250).c_str());
                    //     } else {
                    //         hk::diag::logLine(value.substr(slice, frameSize - 1).c_str());
                    //     }
                    //     slice += 250;
                    // }
                    if (mMessageCallback) {
                        mMessageCallback(value.c_str(), frameSize);
                    }
                    workingFrame->clear();

                    hk::diag::logLine("Archipelago Read Thread Frame Processed.");
                }
            } else {
                hk::diag::logLine("Archipelago Read Thread Current Frame not data.");
            }

            // Refer to update about connection assumptions.
            resetPingTimer();

            delete curFrame;

        } else {
            hk::diag::logLine("WebSocketClient::tryGetPacket() returned nullptr! Errno: 0x%x",
                mWebSocket->mSockErrno);
            break;
        }
    }

    delete workingFrame;
    mWebSocket->signalReset();
    hk::diag::logLine("Archipelago Read Thread ending.");
}
