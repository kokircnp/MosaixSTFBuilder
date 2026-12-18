
#ifndef MXCR_PARSER_H
#define MXCR_PARSER_H

#include <cstdint>
#include <cstddef>
#include <vector>

class MxcrParser
{
public:
    enum class RecordType : uint8_t
    {
        Data          = 1,
        Trigger       = 2,
        Heartbeat     = 3,
        ReadoutStatus = 4
    };

    struct Record
    {
        RecordType type;
        std::vector<uint8_t> raw;
        std::vector<uint16_t> payload;

        // Provisional timing fields
        uint16_t dataWindowRaw = 0;

        uint16_t triggerWindowRaw = 0;
        uint32_t triggerIdRaw = 0;
        uint64_t triggerExtendedWindowRaw = 0;
        uint32_t triggerFineRaw = 0;

        uint32_t heartbeatTriggerCountRaw = 0;
        uint64_t heartbeatWindowRaw = 0;

    };

    void Reset();

    void Append(const void* data, std::size_t size);

    bool ParseHeader();

    bool NextRecord(Record& record);

    bool HasHeader() const
    {
        return headerParsed_;
    }

    std::size_t BufferedBytes() const
    {
        return buffer_.size() - offset_;
    }

private:
    std::vector<uint8_t> buffer_;

    std::size_t offset_ = 0;

    bool headerParsed_ = false;
    bool hasPayload_ = false;

    uint16_t version_ = 0;
    uint16_t headerSize_ = 0;
    uint32_t flags_ = 0;

    static uint16_t ReadU16(const uint8_t* p);
    static uint32_t ReadU32(const uint8_t* p);
    static uint64_t ReadU64(const uint8_t* p);

    void CompactBuffer();
};

#endif
