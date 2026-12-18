
#include "MxcrParser.h"

#include <cstring>
#include <stdexcept>
#include <utility>

void MxcrParser::Reset()
{
    buffer_.clear();
    offset_ = 0;

    headerParsed_ = false;
    hasPayload_ = false;

    version_ = 0;
    headerSize_ = 0;
    flags_ = 0;
}

void MxcrParser::Append(const void* data, std::size_t size)
{
    if (size == 0)
        return;

    if (data == nullptr)
        throw std::invalid_argument("Null input data");

    const auto* p = static_cast<const uint8_t*>(data);

    buffer_.insert(buffer_.end(), p, p + size);
}

uint16_t MxcrParser::ReadU16(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0])
         | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t MxcrParser::ReadU32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t MxcrParser::ReadU64(const uint8_t* p)
{
    return static_cast<uint64_t>(ReadU32(p))
         | (static_cast<uint64_t>(ReadU32(p + 4)) << 32);
}


bool MxcrParser::ParseHeader()
{
    if (headerParsed_)
        return true;

    if (BufferedBytes() < 16)
        return false;

    const auto* p = buffer_.data() + offset_;

    if (std::memcmp(p, "MXCRAW01", 8) != 0)
        throw std::runtime_error("Invalid MXCR magic");

    version_ = ReadU16(p + 8);
    headerSize_ = ReadU16(p + 10);
    flags_ = ReadU32(p + 12);

    if (version_ != 2)
        throw std::runtime_error("Unsupported MXCR version");

    if (headerSize_ < 48)
        throw std::runtime_error("Invalid MXCR header size");

    if (BufferedBytes() < headerSize_)
        return false;

    hasPayload_ = (flags_ & 0x1) != 0;

    offset_ += headerSize_;
    headerParsed_ = true;

    CompactBuffer();

    return true;
}

bool MxcrParser::NextRecord(Record& record)
{
    if (!ParseHeader())
        return false;

    if (BufferedBytes() < 1)
        return false;

    const auto* p = buffer_.data() + offset_;

    const uint8_t type = p[0];

    std::size_t recordSize = 0;
    std::size_t payloadWords = 0;

    switch (type)
    {
        case 1:
        case 4:
        {
            if (BufferedBytes() < 28)
                return false;

            const uint16_t nWords = ReadU16(p + 2);

            payloadWords = hasPayload_ ? nWords : 0;

            recordSize = 28 + 2 * payloadWords;

            break;
        }

        case 2:
            recordSize = 20;
            break;

        case 3:
            recordSize = 16;
            break;

        default:
            throw std::runtime_error("Unknown MXCR record type");
    }

    if (BufferedBytes() < recordSize)
        return false;

    Record result{};

    result.type = static_cast<RecordType>(type);

    result.raw.assign(p, p + recordSize);

    result.payload.reserve(payloadWords);

    for (std::size_t i = 0; i < payloadWords; ++i)
    {
        result.payload.push_back(ReadU16(p + 28 + 2 * i));
    }

    // Extract provisional timing fields.
    switch (result.type)
    {
        case RecordType::Data:
            result.dataWindowRaw = ReadU16(p + 4);
            break;

        case RecordType::Trigger:
            result.triggerWindowRaw = ReadU16(p + 2);
            result.triggerIdRaw = ReadU32(p + 4);
            result.triggerExtendedWindowRaw = ReadU64(p + 8);
            result.triggerFineRaw = ReadU32(p + 16);
            break;

        case RecordType::Heartbeat:
            result.heartbeatTriggerCountRaw = ReadU32(p + 4);
            result.heartbeatWindowRaw = ReadU64(p + 8);
            break;

        case RecordType::ReadoutStatus:
            break;
    }


    record = std::move(result);

    offset_ += recordSize;

    CompactBuffer();

    return true;
}

void MxcrParser::CompactBuffer()
{
    if (offset_ == buffer_.size())
    {
        buffer_.clear();
        offset_ = 0;
    }
    else if (offset_ >= 65536 && offset_ >= buffer_.size() / 2)
    {
        buffer_.erase(buffer_.begin(), buffer_.begin() + offset_);
        offset_ = 0;
    }
}
