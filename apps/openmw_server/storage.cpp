#include "storage.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <variant>

#include <sqlite3.h>

#include <components/debug/debuglog.hpp>
#include <components/files/conversion.hpp>
#include <components/sqlite3/db.hpp>
#include <components/sqlite3/transaction.hpp>

namespace OMWServer
{
    namespace
    {
        // FULL syncs the log on every commit, so a reported commit survives a machine crash
        constexpr const char* schema = R"(
            PRAGMA journal_mode = WAL;
            PRAGMA synchronous = FULL;
            CREATE TABLE IF NOT EXISTS records (
                kind TEXT NOT NULL,
                key TEXT NOT NULL,
                data BLOB NOT NULL,
                PRIMARY KEY (kind, key)
            ) WITHOUT ROWID;
        )";

        struct FinalizeStatement
        {
            void operator()(sqlite3_stmt* statement) const noexcept { sqlite3_finalize(statement); }
        };
        using Statement = std::unique_ptr<sqlite3_stmt, FinalizeStatement>;

        Statement prepare(sqlite3& db, const char* text)
        {
            sqlite3_stmt* statement = nullptr;
            if (sqlite3_prepare_v2(&db, text, -1, &statement, nullptr) != SQLITE_OK)
                throw std::runtime_error(std::string("cannot prepare a statement: ") + sqlite3_errmsg(&db));
            return Statement(statement);
        }

        void bindText(sqlite3& db, sqlite3_stmt& statement, int index, const std::string& value)
        {
            if (sqlite3_bind_text(&statement, index, value.data(), static_cast<int>(value.size()), SQLITE_STATIC)
                != SQLITE_OK)
                throw std::runtime_error(std::string("cannot bind text: ") + sqlite3_errmsg(&db));
        }

        void step(sqlite3& db, sqlite3_stmt& statement)
        {
            const int result = sqlite3_step(&statement);
            sqlite3_reset(&statement);
            if (result != SQLITE_DONE)
                throw std::runtime_error(std::string("cannot write a record: ") + sqlite3_errmsg(&db));
        }

        class SqliteStorage final : public Storage
        {
        public:
            explicit SqliteStorage(const std::filesystem::path& path)
                : mDb(Sqlite3::makeDb(Files::pathToUnicodeString(path), schema))
                , mPut(prepare(*mDb, "INSERT OR REPLACE INTO records (kind, key, data) VALUES (?1, ?2, ?3)"))
                , mErase(prepare(*mDb, "DELETE FROM records WHERE kind = ?1 AND key = ?2"))
                , mGet(prepare(*mDb, "SELECT data FROM records WHERE kind = ?1 AND key = ?2"))
                , mGetAll(prepare(*mDb, "SELECT key, data FROM records WHERE kind = ?1 ORDER BY key"))
            {
                mThread = std::thread([this] { run(); });
            }

            ~SqliteStorage() override
            {
                {
                    std::lock_guard lock(mMutex);
                    mStopping = true;
                }
                mWake.notify_all();
                mThread.join();
            }

            std::uint64_t commit(std::vector<Write> writes) override
            {
                std::uint64_t number = 0;
                {
                    std::lock_guard lock(mMutex);
                    number = ++mQueuedCommits;
                    mJobs.push_back(CommitJob{ number, std::move(writes) });
                }
                mWake.notify_all();
                return number;
            }

            std::uint64_t committed() const override { return mCommitted.load(std::memory_order_acquire); }

            void requestLoad(std::uint64_t ticket, std::string kind, std::string key) override
            {
                {
                    std::lock_guard lock(mMutex);
                    mJobs.push_back(LoadJob{ ticket, std::move(kind), std::move(key) });
                }
                mWake.notify_all();
            }

            void takeLoaded(std::vector<Loaded>& out) override
            {
                std::lock_guard lock(mMutex);
                for (Loaded& loaded : mLoaded)
                    out.push_back(std::move(loaded));
                mLoaded.clear();
            }

            void flush() override
            {
                std::unique_lock lock(mMutex);
                mIdle.wait(lock, [this] { return mJobs.empty() && !mBusy; });
            }

            std::optional<std::vector<std::byte>> loadNow(const std::string& kind, const std::string& key) override
            {
                constexpr std::uint64_t ticket = ~std::uint64_t(0);
                requestLoad(ticket, kind, key);
                flush();
                std::lock_guard lock(mMutex);
                for (auto it = mLoaded.begin(); it != mLoaded.end(); ++it)
                {
                    if (it->mTicket != ticket)
                        continue;
                    Loaded loaded = std::move(*it);
                    mLoaded.erase(it);
                    if (loaded.mFailed)
                        throw std::runtime_error("cannot read " + kind + " " + key);
                    return std::move(loaded.mData);
                }
                throw std::logic_error("the storage thread gave no answer");
            }

            std::vector<std::pair<std::string, std::vector<std::byte>>> loadAllNow(const std::string& kind) override
            {
                // The worker can't take a job while we hold the lock
                std::unique_lock lock(mMutex);
                mIdle.wait(lock, [this] { return mJobs.empty() && !mBusy; });
                std::vector<std::pair<std::string, std::vector<std::byte>>> result;
                bindText(*mDb, *mGetAll, 1, kind);
                while (true)
                {
                    const int step = sqlite3_step(mGetAll.get());
                    if (step == SQLITE_DONE)
                        break;
                    if (step != SQLITE_ROW)
                    {
                        sqlite3_reset(mGetAll.get());
                        throw std::runtime_error(std::string("cannot read records: ") + sqlite3_errmsg(mDb.get()));
                    }
                    const auto* key = reinterpret_cast<const char*>(sqlite3_column_text(mGetAll.get(), 0));
                    const auto* data = static_cast<const std::byte*>(sqlite3_column_blob(mGetAll.get(), 1));
                    const int size = sqlite3_column_bytes(mGetAll.get(), 1);
                    result.emplace_back(std::string(key ? key : ""), std::vector<std::byte>(data, data + size));
                }
                sqlite3_reset(mGetAll.get());
                return result;
            }

            Statistics statistics() const override
            {
                std::lock_guard lock(mMutex);
                return mStatistics;
            }

        private:
            struct CommitJob
            {
                std::uint64_t mNumber;
                std::vector<Write> mWrites;
            };
            struct LoadJob
            {
                std::uint64_t mTicket;
                std::string mKind;
                std::string mKey;
            };
            using Job = std::variant<CommitJob, LoadJob>;

            void run()
            {
                while (true)
                {
                    Job job;
                    {
                        std::unique_lock lock(mMutex);
                        mIdle.notify_all();
                        mWake.wait(lock, [this] { return mStopping || !mJobs.empty(); });
                        if (mJobs.empty())
                            return;
                        job = std::move(mJobs.front());
                        mJobs.pop_front();
                        mBusy = true;
                    }
                    if (auto* commitJob = std::get_if<CommitJob>(&job))
                        runCommit(*commitJob);
                    else
                        runLoad(std::get<LoadJob>(job));
                    std::lock_guard lock(mMutex);
                    mBusy = false;
                }
            }

            void runCommit(const CommitJob& job)
            {
                // Retry, since nothing after it may be reported done first
                for (int attempt = 1;; ++attempt)
                {
                    const auto start = std::chrono::steady_clock::now();
                    std::uint64_t bytes = 0;
                    try
                    {
                        Sqlite3::Transaction transaction(*mDb, Sqlite3::TransactionMode::Immediate);
                        for (const Write& write : job.mWrites)
                        {
                            sqlite3_stmt& statement = write.mData ? *mPut : *mErase;
                            bindText(*mDb, statement, 1, write.mKind);
                            bindText(*mDb, statement, 2, write.mKey);
                            if (write.mData)
                            {
                                bytes += write.mData->size();
                                // sqlite stores a null pointer as NULL, not an empty blob
                                const int bound = write.mData->empty()
                                    ? sqlite3_bind_zeroblob(&statement, 3, 0)
                                    : sqlite3_bind_blob(&statement, 3, write.mData->data(),
                                          static_cast<int>(write.mData->size()), SQLITE_STATIC);
                                if (bound != SQLITE_OK)
                                    throw std::runtime_error(std::string("cannot bind data: ") + sqlite3_errmsg(mDb.get()));
                            }
                            step(*mDb, statement);
                        }
                        transaction.commit();
                    }
                    catch (const std::exception& e)
                    {
                        Log(Debug::Error) << "Storage: transaction " << job.mNumber << " failed (attempt " << attempt
                                          << "): " << e.what();
                        std::this_thread::sleep_for(std::chrono::milliseconds(std::min(attempt, 10) * 100));
                        continue;
                    }
                    const double ms
                        = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                    if (ms > 250)
                        Log(Debug::Warning) << "Storage: transaction " << job.mNumber << " took " << ms << " ms";
                    {
                        std::lock_guard lock(mMutex);
                        ++mStatistics.mCommits;
                        mStatistics.mBytes += bytes;
                        mStatistics.mTotalMs += ms;
                        mStatistics.mMaxMs = std::max(mStatistics.mMaxMs, ms);
                    }
                    mCommitted.store(job.mNumber, std::memory_order_release);
                    return;
                }
            }

            void runLoad(const LoadJob& job)
            {
                Loaded loaded;
                loaded.mTicket = job.mTicket;
                loaded.mKind = job.mKind;
                loaded.mKey = job.mKey;
                try
                {
                    bindText(*mDb, *mGet, 1, job.mKind);
                    bindText(*mDb, *mGet, 2, job.mKey);
                    const int result = sqlite3_step(mGet.get());
                    if (result == SQLITE_ROW)
                    {
                        const auto* data = static_cast<const std::byte*>(sqlite3_column_blob(mGet.get(), 0));
                        const int size = sqlite3_column_bytes(mGet.get(), 0);
                        loaded.mData = std::vector<std::byte>(data, data + size);
                    }
                    else if (result != SQLITE_DONE)
                        throw std::runtime_error(std::string("cannot read a record: ") + sqlite3_errmsg(mDb.get()));
                    sqlite3_reset(mGet.get());
                }
                catch (const std::exception& e)
                {
                    sqlite3_reset(mGet.get());
                    Log(Debug::Error) << "Storage: cannot load " << job.mKind << " " << job.mKey << ": " << e.what();
                    loaded.mFailed = true;
                    loaded.mData.reset();
                }
                std::lock_guard lock(mMutex);
                mLoaded.push_back(std::move(loaded));
            }

            Sqlite3::Db mDb;
            Statement mPut;
            Statement mErase;
            Statement mGet;
            Statement mGetAll;

            mutable std::mutex mMutex;
            std::condition_variable mWake;
            std::condition_variable mIdle;
            std::deque<Job> mJobs;
            std::vector<Loaded> mLoaded;
            std::uint64_t mQueuedCommits = 0;
            std::atomic<std::uint64_t> mCommitted{ 0 };
            Statistics mStatistics;
            bool mBusy = false;
            bool mStopping = false;
            std::thread mThread;
        };
    }

    std::unique_ptr<Storage> openSqliteStorage(const std::filesystem::path& path)
    {
        return std::make_unique<SqliteStorage>(path);
    }
}
