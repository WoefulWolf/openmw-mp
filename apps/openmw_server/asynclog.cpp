#include "asynclog.hpp"

#include <iostream>

namespace OMWServer
{
    // Log locks for a whole line, so records from different threads don't interleave
    class AsyncLog::Buffer final : public std::streambuf
    {
    public:
        Buffer(AsyncLog& log, std::streambuf* target)
            : mLog(log)
            , mTarget(target)
        {
        }

    protected:
        int_type overflow(int_type c) override
        {
            if (c != traits_type::eof())
            {
                std::lock_guard lock(mRecordMutex);
                mRecord.push_back(traits_type::to_char_type(c));
            }
            return traits_type::not_eof(c);
        }

        std::streamsize xsputn(const char_type* s, std::streamsize count) override
        {
            std::lock_guard lock(mRecordMutex);
            mRecord.append(s, static_cast<std::size_t>(count));
            return count;
        }

        int sync() override
        {
            std::string record;
            {
                std::lock_guard lock(mRecordMutex);
                record.swap(mRecord);
            }
            if (!record.empty())
                mLog.push(mTarget, std::move(record));
            return 0;
        }

    private:
        AsyncLog& mLog;
        std::streambuf* mTarget;
        std::mutex mRecordMutex;
        std::string mRecord;
    };

    AsyncLog::AsyncLog()
    {
        mOriginalOut = std::cout.rdbuf();
        mOriginalErr = std::cerr.rdbuf();
        mOut = std::make_unique<Buffer>(*this, mOriginalOut);
        mErr = std::make_unique<Buffer>(*this, mOriginalErr);
        mWorker = std::thread([this] { run(); });
        std::cout.rdbuf(mOut.get());
        std::cerr.rdbuf(mErr.get());
    }

    AsyncLog::~AsyncLog()
    {
        std::cout.flush();
        std::cerr.flush();
        std::cout.rdbuf(mOriginalOut);
        std::cerr.rdbuf(mOriginalErr);
        {
            std::lock_guard lock(mMutex);
            mStop = true;
        }
        mWake.notify_one();
        mWorker.join();
    }

    void AsyncLog::push(std::streambuf* target, std::string&& record)
    {
        {
            std::lock_guard lock(mMutex);
            mQueue.emplace_back(target, std::move(record));
        }
        mWake.notify_one();
    }

    void AsyncLog::run()
    {
        std::unique_lock lock(mMutex);
        while (true)
        {
            mWake.wait(lock, [&] { return mStop || !mQueue.empty(); });
            if (mQueue.empty() && mStop)
                return;
            std::deque<std::pair<std::streambuf*, std::string>> batch;
            batch.swap(mQueue);
            lock.unlock();
            for (auto& [target, record] : batch)
            {
                target->sputn(record.data(), static_cast<std::streamsize>(record.size()));
                target->pubsync();
            }
            lock.lock();
        }
    }
}
