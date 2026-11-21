#ifndef OPENMW_SERVER_ASYNCLOG_H
#define OPENMW_SERVER_ASYNCLOG_H

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <streambuf>
#include <string>
#include <thread>

namespace OMWServer
{
    /// Moves log writing off the tick thread: the engine flushes every line, and one slow write
    /// stalls the world. Records reach the original buffers unchanged and in order.
    class AsyncLog
    {
    public:
        AsyncLog();
        ~AsyncLog();

        AsyncLog(const AsyncLog&) = delete;
        AsyncLog& operator=(const AsyncLog&) = delete;

    private:
        class Buffer;

        void run();
        void push(std::streambuf* target, std::string&& record);

        std::mutex mMutex;
        std::condition_variable mWake;
        std::deque<std::pair<std::streambuf*, std::string>> mQueue;
        bool mStop = false;
        std::unique_ptr<Buffer> mOut;
        std::unique_ptr<Buffer> mErr;
        std::streambuf* mOriginalOut = nullptr;
        std::streambuf* mOriginalErr = nullptr;
        std::thread mWorker;
    };
}

#endif
