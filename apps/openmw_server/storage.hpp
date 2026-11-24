#ifndef OPENMW_SERVER_STORAGE_H
#define OPENMW_SERVER_STORAGE_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace OMWServer
{
    /// Records by kind and key, in savegame form. Commits and loads run in order on a worker
    /// thread, so a load sees every commit queued before it.
    class Storage
    {
    public:
        struct Write
        {
            std::string mKind;
            std::string mKey;
            std::optional<std::vector<std::byte>> mData; // Empty to erase
        };

        struct Loaded
        {
            std::uint64_t mTicket = 0;
            std::string mKind;
            std::string mKey;
            std::optional<std::vector<std::byte>> mData; // Empty if there's no such record
            bool mFailed = false;
        };

        struct Statistics
        {
            std::uint64_t mCommits = 0;
            std::uint64_t mBytes = 0;
            double mTotalMs = 0;
            double mMaxMs = 0;
        };

        virtual ~Storage() = default;

        /// One transaction; returns its number, which committed() reaches once it's on disk
        virtual std::uint64_t commit(std::vector<Write> writes) = 0;

        /// Last transaction on disk
        virtual std::uint64_t committed() const = 0;

        /// The answer comes from a later takeLoaded
        virtual void requestLoad(std::uint64_t ticket, std::string kind, std::string key) = 0;

        /// Appends the answers that have arrived
        virtual void takeLoaded(std::vector<Loaded>& out) = 0;

        virtual void flush() = 0;

        /// Blocking, for startup only. Throws if the database can't be read.
        virtual std::optional<std::vector<std::byte>> loadNow(const std::string& kind, const std::string& key) = 0;

        /// Blocking, for startup only. Throws on failure.
        virtual std::vector<std::pair<std::string, std::vector<std::byte>>> loadAllNow(const std::string& kind) = 0;

        virtual Statistics statistics() const = 0;
    };

    /// WAL with synchronous commits
    std::unique_ptr<Storage> openSqliteStorage(const std::filesystem::path& path);
}

#endif
