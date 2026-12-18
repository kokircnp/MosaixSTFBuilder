#ifndef MOSAIX_STF_SPLITTER_H
#define MOSAIX_STF_SPLITTER_H

#include <cstdint>
#include <cstddef>
#include <deque>
#include <vector>
#include <stdexcept>
#include <utility>

#include "MxcrParser.h"

class MosaixSTFSplitter
{
public:
    struct Frame
    {
        uint32_t id = 0;
        uint64_t startWindow = 0;
        uint64_t recordCount = 0;
        std::vector<uint8_t> payload;
    };

    void Reset()
    {
        current_ = Frame{};
        completed_.clear();
        hasFrame_ = false;
        lastTriggerId_ = 0;
        preTriggerData_ = 0;
        backwardData_ = 0;
        hasDataWindow_ = false;
        lastDataWindow_ = 0;
    }

    void Process(const MxcrParser::Record& record)
    {
        using Type = MxcrParser::RecordType;

        if (record.type == Type::Trigger) {

            const auto id = record.triggerIdRaw;

            if (id == 0 || id != lastTriggerId_ + 1)
                throw std::runtime_error(
                    "Non-consecutive trigger ID");

            if (hasFrame_) {
                completed_.push_back(
                    std::move(current_));
            }

            current_ = Frame{};
            current_.id = id - 1;
            current_.startWindow =
                record.triggerWindowRaw;

            lastTriggerId_ = id;
            hasFrame_ = true;

            Append(current_, record);
        }
        else if (record.type == Type::Data) {

            const uint16_t raw = record.dataWindowRaw;

            if (hasDataWindow_) {
                const uint32_t diff =
                    (uint32_t(raw) + 65536u
                     - lastDataWindow_) % 65536u;

                if (diff >= 32768u) {
                    ++backwardData_;
                    return;
                }
            }

            lastDataWindow_ = raw;
            hasDataWindow_ = true;

            if (!hasFrame_) {
                ++preTriggerData_;
                return;
            }

            // Assign DATA by arrival order.
            Append(current_, record);
        }
    }

    bool NextFrame(Frame& frame)
    {
        if (completed_.empty())
            return false;

        frame = std::move(completed_.front());
        completed_.pop_front();
        return true;
    }

    uint64_t PreTriggerData() const
    {
        return preTriggerData_;
    }

    uint64_t BackwardData() const
    {
        return backwardData_;
    }

    size_t PendingData() const
    {
        return hasFrame_
            ? current_.recordCount - 1
            : 0;
    }

    size_t OpenFrames() const
    {
        return hasFrame_ ? 1 : 0;
    }

private:
    Frame current_;
    std::deque<Frame> completed_;

    bool hasFrame_ = false;
    uint32_t lastTriggerId_ = 0;
    uint64_t preTriggerData_ = 0;
    uint64_t backwardData_ = 0;
    bool hasDataWindow_ = false;
    uint16_t lastDataWindow_ = 0;

    static void Append(
        Frame& frame,
        const MxcrParser::Record& record)
    {
        frame.payload.insert(
            frame.payload.end(),
            record.raw.begin(),
            record.raw.end());

        ++frame.recordCount;
    }
};

#endif
