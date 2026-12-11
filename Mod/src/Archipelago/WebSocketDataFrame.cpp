#include "Archipelago/WebSocketDataFrame.h"
#include <ctime>
#include <random>
#include <zlib.h>

WebSocketDataFrame::WebSocketDataFrame(WebSocketFragment isFragment, WebSocketPerMessageDeflate isDeflate,
    WebSocketOpcode opcode, WebSocketMask isMasked, u64 length, DataFrameVector* payload) {
    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);

    mPayload = nullptr;

    mFragment = isFragment;
    mIsDeflate = isDeflate;
    mOpcode = opcode;
    mIsMask = isMasked;
    mPayloadLength = length;
    setPayload(*payload);

    if (mIsDeflate == WebSocketPerMessageDeflate::DeflateExtensionEnabled)
        compressPayload();

    if (isMasked == WebSocketMask::MASKED) {
        std::srand(std::time(0));
        mMaskingKey = std::rand();
        maskPayload();
    }
}

WebSocketDataFrame::WebSocketDataFrame(WebSocketFragment isFragment, WebSocketPerMessageDeflate isDeflate,
    WebSocketMask isMasked, u64 length, const char* payload) {
    DataFrameVector payloadBytes(length);
    // Handle encountering null char at some point
    for (size_t i = 0; i < length; i++) {
        payloadBytes.push_back(payload[i]);
    }
    WebSocketDataFrame(isFragment, isDeflate, WebSocketOpcode::TEXT, isMasked, length, &payloadBytes);
}

WebSocketDataFrame::WebSocketDataFrame(DataFrameVector frameData) {
    mPayload = nullptr;
    deserializeHeader(frameData);
}

// default constructor

// default destructor
WebSocketDataFrame::~WebSocketDataFrame() {
    if (mPayload)
        delete[] mPayload;
}

u64 WebSocketDataFrame::getExtendedHeaderSize() {
    u64 extendedSize = 0;
    if (mIsMask) {
        extendedSize += 4;
    }
    if (mPayloadLength > WebSocketPayloadLength::NonExtended) {
        extendedSize += 2;

        // 64 bit size
        if (mPayloadLength > WebSocketPayloadLength::Extended16) {
            extendedSize += 6;
        }
    }

    return extendedSize;
}

// Initializes mPayload and copies the data of payload into it
void WebSocketDataFrame::setPayload(const DataFrameVector& payload) {
    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);
    if (mPayload)
        delete[] mPayload;
    // ArchipelagoSocket::sArchipelagoSocketHeap->free(mPayload);

    mPayload = nullptr;
    if (mPayloadLength <= 0)
        hk::diag::logLine("Invalid size %d, set failed.", mPayloadLength);
    mPayload = new (ArchipelagoSocket::sArchipelagoSocketHeap) u8[mPayloadLength];

    // mPayload = static_cast<u8*>(ArchipelagoSocket::sArchipelagoSocketHeap->alloc(payload->size() * sizeof(u8)));

    for (int i = 0; i < mPayloadLength; i++) {
        hk::diag::logLine("Incoming Char %d", payload.at(i));
        mPayload[i] = payload.at(i);
        hk::diag::logLine("Payload Char %d", getData(i));
    }
}

// Initializes mPayload and copies the data of payload into it
void WebSocketDataFrame::setPayload(int size) {
    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);
    mPayloadLength = size;
    if (mPayload)
        delete[] mPayload;
    // ArchipelagoSocket::sArchipelagoSocketHeap->free(mPayload);

    mPayload = nullptr;
    if (size != mPayloadLength)
        hk::diag::logLine("Invalid size %d, set failed. actual %d", size, mPayloadLength);
    mPayload = new (ArchipelagoSocket::sArchipelagoSocketHeap) u8[mPayloadLength];

    // mPayload = static_cast<u8*>(ArchipelagoSocket::sArchipelagoSocketHeap->alloc(payload->size() * sizeof(u8)));
}

void WebSocketDataFrame::setData(int index, u8 data) {
    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);
    // hk::diag::logLine("set %d to %d", index, data);

    if (mPayload && index < mPayloadLength) {
        mPayload[index] = data;
    } else {
        if (!mPayload)
            hk::diag::logLine("mPayload NULL");
    }
}

u8 WebSocketDataFrame::getData(int index) {
    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);
    // hk::diag::logLine("get %d", index);

    if (mPayload && index < mPayloadLength) {
        // hk::diag::logLine("got %d", mPayload[index]);
        return mPayload[index];
    }
    return '?';
}

const char* WebSocketDataFrame::getPayloadCstr() {
    sead::ScopedCurrentHeapSetter setter(ArchipelagoSocket::sArchipelagoSocketHeap);

    char cstr[mPayloadLength];
    for (int i = 0; i < mPayloadLength; i++) {
        cstr[i] = mPayload[i];
    }
    return cstr;
}

void WebSocketDataFrame::compressPayload() {
    uLong sourceLen = mPayloadLength;
    uLong destLen = compressBound(sourceLen);

    DataFrameVector compressedData(destLen);

    int result = compress(
        reinterpret_cast<Bytef*>(compressedData.data()), &destLen,
        reinterpret_cast<const Bytef*>(mPayload), sourceLen);

    if (result != Z_OK) {
        mIsDeflate = WebSocketPerMessageDeflate::DeflateExtensionDisabled;
        mFragment = WebSocketFragment::FAIL;
        return; // Compression failed
    }

    compressedData.resize(destLen);

    setPayload(compressedData.size());
    for (int i = 0; i < mPayloadLength; i++) {
        setData(i, compressedData.at(i));
    }
}

void WebSocketDataFrame::decompressPayload() {
    uLong sourceLen = mPayloadLength;
    uLong destLen = 4096;

    DataFrameVector uncompressedData(destLen);

    int result = uncompress(
        reinterpret_cast<Bytef*>(uncompressedData.data()), &destLen,
        reinterpret_cast<const Bytef*>(mPayload), sourceLen);

    if (result != Z_OK) {
        hk::diag::logLine("ZLIB result: %d", result);
        switch (result) {
        case Z_BUF_ERROR:
            hk::diag::logLine("ZLIB buffer error");

            break;
        case Z_DATA_ERROR:
            hk::diag::logLine("ZLIB invalid data");
            break;
        case Z_STREAM_ERROR:
            hk::diag::logLine("ZLIB bad parameter or state");
            break;
        case Z_MEM_ERROR:
            hk::diag::logLine("ZLIB out of memory");
            break;
        case Z_ERRNO:
            hk::diag::logLine("ZLIB File system error");
            /* code */
            break;
        }
        mIsDeflate = WebSocketPerMessageDeflate::DeflateExtensionDisabled;
        mFragment = WebSocketFragment::FAIL;
        return; // Compression failed
    }

    uncompressedData.resize(destLen);

    setPayload(uncompressedData.size());
    for (int i = 0; i < mPayloadLength; i++) {
        setData(i, uncompressedData.at(i));
    }
}

void WebSocketDataFrame::maskPayload() {
    // Split the masking key into bytes
    u8 maskBytes[4];
    for (size_t index = 0; index < 4; index++)
        maskBytes[index] = (mMaskingKey >> (24 - 8 * index)) & 0xFF;
    for (size_t i = 0; i < mPayloadLength; i++) {
        mPayload[i] = mPayload[i] ^ maskBytes[i % 4];
    }
}

// When this returns 0, full length of the payload is in mPayloadLength
u64 WebSocketDataFrame::encodePayloadLength() {
    if (mPayloadLength <= WebSocketPayloadLength::NonExtended) {
        return 0;
    } else if (mPayloadLength < 65535) {
        mPayloadLength = 126;
    } else {
        mPayloadLength = 127;
    }
    return mPayloadLength;
}

DataFrameVector WebSocketDataFrame::serialize() {
    int totalFrameSize = mPayloadLength + 4;
    DataFrameVector out(totalFrameSize);
    u64 payloadSize = encodePayloadLength();

    u8 encodedByte = 0;
    encodedByte = (mFragment << 7) | (mIsDeflate << 6) | (mOpcode);
    out.push_back(encodedByte);
    encodedByte = 0;
    encodedByte = (mIsMask << 7) | (mPayloadLength);
    out.push_back(encodedByte);
    encodedByte = 0;
    if (payloadSize > 0) {
        int extendedMax = mPayloadLength == WebSocketPayloadLength::Extended16 ? 16 : 64;
        for (size_t index = 0; index < (extendedMax / 8); index++)
            out.push_back((payloadSize >> (extendedMax - 8 * index)) & 0xFF);
    }
    if (mMaskingKey == WebSocketMask::MASKED) {
        for (size_t index = 0; index < 4; index++)
            out.push_back((mMaskingKey >> (24 - 8 * index)) & 0xFF);
    }
    for (size_t i = 0; i < mPayloadLength; i++) {
        out.push_back(mPayload[i]);
    }
    return out;
}

void WebSocketDataFrame::deserializeHeader(DataFrameVector header) {
    // Deserializing the header failed due to header size being below minimum.
    if (header.size() < WebSocketHeaderSizes::MinimumHeader) {
        mFragment = WebSocketFragment::FAIL;
        return;
    }

    u8 curByte = header[0];
    mFragment = curByte & (WebSocketFragment::FINAL << 7) ? WebSocketFragment::FINAL : WebSocketFragment::MORE;
    mIsDeflate = curByte & (WebSocketPerMessageDeflate::DeflateExtensionEnabled << 6) ? WebSocketPerMessageDeflate::DeflateExtensionEnabled : WebSocketPerMessageDeflate::DeflateExtensionDisabled;
    if (!mFragment) {
        mOpcode = CONTINUATION;
    } else {
        mOpcode = static_cast<WebSocketOpcode>(curByte & 15);
    }
    curByte = header[1];
    mIsMask = curByte & (WebSocketMask::MASKED << 7) ? WebSocketMask::MASKED : WebSocketMask::UNMASKED;
    mPayloadLength = curByte & 127;
}

void WebSocketDataFrame::deserializeExtendedHeader(DataFrameVector header) {
    // Deserializing the header failed due to header size being below minimum.
    if (header.size() < WebSocketHeaderSizes::MinimumHeader) {
        mFragment = WebSocketFragment::FAIL;
        return;
    }

    size_t curIndex = 0;
    u64 curLength = mPayloadLength;
    mPayloadLength = 0;

    // Extended Payload Length is first in the data frame
    if (curLength > NonExtended) {
        // 64 bits
        if (curLength > Extended16) {
            for (size_t i = 0; i < sizeof(u64); i++)
                mPayloadLength += static_cast<u64>(header[i + curIndex]) << (8 * (7 - i));

            curIndex += sizeof(u64);
        } else {
            // 16 bits
            for (size_t i = 0; i < sizeof(u16); i++) {
                mPayloadLength += static_cast<u64>(header[i + curIndex]) << (8 * (1 - i));
                hk::diag::logLine("Current interpreted payload len = %llu", mPayloadLength);
            }

            curIndex += sizeof(u16);
        }
    }

    // Followed by the masking key if enabled
    if (mIsMask) {
        for (size_t i = 0; i < sizeof(u32); i++)
            mMaskingKey |= static_cast<u32>(header[i + curIndex]) << (8 * (sizeof(u32) - i - 1) - 1);

        curIndex += sizeof(u32);
    }
}

void WebSocketDataFrame::deserializePayload(DataFrameVector& payload) {
    // setPayload(payload);
    // Add unmasking for possible server implementation maybe
    if (mIsDeflate)
        decompressPayload();
}