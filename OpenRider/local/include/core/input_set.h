/// @file
/// The open input plugins and which one each outing comes from.
// @impl 0f87-6ad7-26b7-83a2
#pragma once

#include <openrider/input.h>
#include <openrider/sdk/result.h>

#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace core {

/// The input sources open at once (GarminDB, a GPX folder...), and the
/// source of every outing listed, so that its points are read where it
/// came from. Sources are added before use; the rest is thread-safe.
class InputSet {
public:
    /// One open input plugin: one account at a provider.
    struct Source {
        const or_input_vtable *vtable = nullptr;  ///< the plugin
        void *handle = nullptr;                   ///< its open handle
        std::string name;                         ///< the plugin's name, e.g. "garmindb"
        std::string types;                        ///< the type table its source types resolve with, e.g. "garmin_connect"
        bool confirm_types = false;               ///< its outings' types are to be confirmed by the user
        std::string import_dir;                   ///< folder its outings are files in (imports go there); "" if none
        std::string account = "default";          ///< the account's name, unique for the plugin
        std::string person = "me";                ///< whose outings they are
        std::string store;                        ///< the plugin's own database, where edits go; "" if it has none
    };

    /// An attribute of an outing, as the plugin gives it (OR_ATTRIBUTE_*).
    struct Attribute {
        std::string native_id;  ///< the outing's id in its source
        std::string key;        ///< e.g. "type"
        std::string value;      ///< e.g. "hiking/generic"
    };

    /// Told of a sync's progress (done, total, what is being done); returns
    /// false to cancel.
    using SyncProgress = std::function<bool(size_t, size_t, const std::string &)>;

    /// Adds an open source; the earlier sources win over the later ones
    /// for duplicate outings.
    /// @return its index
    size_t Add(Source source);

    /// The sources, in the order added.
    const std::vector<Source> &Sources() const { return sources_; }

    /// No source.
    bool Empty() const { return sources_.empty(); }

    /// A scan of every source begins: Assign() starts afresh, so that the
    /// ids are those a first scan would give. Those assigned before still
    /// lead to their outings.
    void BeginScan();

    /// Records that outing `native_id` comes from source `source`.
    /// @return the id the application knows it by: `native_id`, unless an
    ///         outing of another source has it already in this scan (two
    ///         accounts); then one made of both, the same at every scan of
    ///         the same sources
    std::string Assign(const std::string &native_id, size_t source);

    /// The id outing `id` has in its source.
    std::string NativeId(const std::string &id) const;

    /// The source of outing `id`; the first one when unknown.
    size_t SourceOf(const std::string &id) const;

    /// The recorded points of outing `id`, read through its source.
    openrider::sdk::Status LoadPoints(const std::string &id, std::vector<or_point> &points) const;

    /// Source `source` keeps the user's edits (it has a store, and its
    /// plugin the functions for it).
    bool CanEdit(size_t source) const;

    /// Has the source of outing `id` record the edit `key` = `value`; a
    /// null `value` takes it back.
    openrider::sdk::Status SetEdit(const std::string &id, const std::string &key, const char *value) const;

    /// The attributes of source `source`'s outings; none if it has none to give.
    openrider::sdk::Result<std::vector<Attribute>> Attributes(size_t source) const;

    /// Source `source` replicates its provider: Sync() does something.
    bool CanSync(size_t source) const;

    /// Has source `source` bring its copy up to date with its provider;
    /// blocks until done, failed, or cancelled by `progress`.
    openrider::sdk::Status Sync(size_t source, const SyncProgress &progress) const;

    /// Closes every source (they are left without handles).
    void CloseAll();

    /// Closes every source and forgets them, and their outings.
    void Clear();

private:
    /// Where an outing comes from.
    struct Owner {
        size_t source = 0;      ///< its source
        std::string native_id;  ///< its id there
        unsigned scan = 0;      ///< the scan that found it there
    };

    std::vector<Source> sources_;         ///< in the order added
    mutable std::mutex mutex_;            ///< guards owner_ and scan_
    std::map<std::string, Owner> owner_;  ///< by the application's outing id
    unsigned scan_ = 0;                   ///< scans begun
};

} // namespace core
