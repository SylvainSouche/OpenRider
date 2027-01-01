#include "core/input_set.h"

#include "core/plugin_thread.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace core {

namespace {

// `vtable` reaches as far as its function `member` (a plugin built for an
// older ABI has a shorter table), and the plugin gives that function.
#define PLUGIN_HAS(vtable, member) \
    ((vtable) && (vtable)->struct_size >= offsetof(or_input_vtable, member) + sizeof(or_input_vtable::member) && \
     (vtable)->member)

// The failure of a call into `source`'s plugin, from the message it left.
openrider::sdk::Status Failure(const InputSet::Source &source, const char *error)
{
    return openrider::sdk::Status::Failure(source.name + ": " + (error[0] ? error : "input plugin failed"));
}

} // namespace

size_t InputSet::Add(Source source)
{
    sources_.push_back(std::move(source));
    return sources_.size() - 1;
}

void InputSet::BeginScan()
{
    std::lock_guard<std::mutex> lock(mutex_);
    ++scan_;
}

std::string InputSet::Assign(const std::string &native_id, size_t source)
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::string id = native_id;
    const auto taken = owner_.find(id);
    if (taken != owner_.end() && taken->second.source != source && taken->second.scan == scan_) {
        // Another source's outing has this id: one of our own, short enough
        // for or_outing::id whatever the native one.
        uint64_t hash = 1469598103934665603ull;  // FNV-1a
        for (unsigned char c : native_id) {
            hash ^= c;
            hash *= 1099511628211ull;
        }
        char own[sizeof or_outing::id];
        std::snprintf(own, sizeof own, "%zu:%016llx", source, static_cast<unsigned long long>(hash));
        id = own;
    }
    owner_[id] = {source, native_id, scan_};
    return id;
}

size_t InputSet::SourceOf(const std::string &id) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = owner_.find(id);
    return found == owner_.end() ? 0 : found->second.source;
}

std::string InputSet::NativeId(const std::string &id) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = owner_.find(id);
    return found == owner_.end() ? id : found->second.native_id;
}

openrider::sdk::Status InputSet::LoadPoints(const std::string &id, std::vector<or_point> &points) const
{
    points.clear();
    if (sources_.empty())
        return openrider::sdk::Status::Failure("no input source");
    const Source &source = sources_[SourceOf(id)];
    if (!source.vtable || !source.vtable->load_points)
        return openrider::sdk::Status::Failure("input " + source.name + " cannot read points");
    const std::string native_id = NativeId(id);
    char error[512] = "";
    auto append = [](void *user, const or_point *point) -> int {
        static_cast<std::vector<or_point> *>(user)->push_back(*point);
        return 0;
    };
    int rc = 0;
    CallPlugin(source.vtable, [&] { rc = source.vtable->load_points(source.handle, native_id.c_str(), append, &points, error, sizeof error); });
    if (rc != 0)
        return openrider::sdk::Status::Failure(error[0] ? error : "cannot read points of " + id);
    return openrider::sdk::Status::Success();
}

bool InputSet::CanEdit(size_t source) const
{
    return source < sources_.size() && !sources_[source].store.empty() &&
           PLUGIN_HAS(sources_[source].vtable, set_edit) && PLUGIN_HAS(sources_[source].vtable, list_attributes);
}

openrider::sdk::Status InputSet::SetEdit(const std::string &id, const std::string &key, const char *value) const
{
    const size_t index = SourceOf(id);
    if (!CanEdit(index))
        return openrider::sdk::Status::Failure("the source of " + id + " keeps no edits");
    const Source &source = sources_[index];
    const std::string native_id = NativeId(id);
    char error[512] = "";
    int rc = 0;
    CallPlugin(source.vtable, [&] {
        rc = source.vtable->set_edit(source.handle, native_id.c_str(), key.c_str(), value, error, sizeof error);
    });
    return rc == 0 ? openrider::sdk::Status::Success() : Failure(source, error);
}

openrider::sdk::Result<std::vector<InputSet::Attribute>> InputSet::Attributes(size_t index) const
{
    using Attributes = openrider::sdk::Result<std::vector<Attribute>>;
    std::vector<Attribute> attributes;
    if (index >= sources_.size() || !PLUGIN_HAS(sources_[index].vtable, list_attributes))
        return Attributes::Success(attributes);
    const Source &source = sources_[index];
    auto append = [](void *user, const char *outing_id, const char *key, const char *value) -> int {
        static_cast<std::vector<Attribute> *>(user)->push_back({outing_id, key, value});
        return 0;
    };
    char error[512] = "";
    int rc = 0;
    CallPlugin(source.vtable, [&] {
        rc = source.vtable->list_attributes(source.handle, append, &attributes, error, sizeof error);
    });
    return rc == 0 ? Attributes::Success(std::move(attributes)) : Attributes::Failure(Failure(source, error).error);
}

bool InputSet::CanSync(size_t source) const
{
    return source < sources_.size() && PLUGIN_HAS(sources_[source].vtable, sync);
}

openrider::sdk::Status InputSet::Sync(size_t index, const SyncProgress &progress) const
{
    if (!CanSync(index))
        return openrider::sdk::Status::Success();
    const Source &source = sources_[index];
    auto report = [](void *user, size_t done, size_t total, const char *text) -> int {
        const SyncProgress &told = *static_cast<const SyncProgress *>(user);
        return told && !told(done, total, text) ? 1 : 0;
    };
    char error[512] = "";
    int rc = 0;
    CallPlugin(source.vtable, [&] {
        rc = source.vtable->sync(source.handle, report, const_cast<SyncProgress *>(&progress), error, sizeof error);
    });
    return rc == 0 ? openrider::sdk::Status::Success() : Failure(source, error);
}

#undef PLUGIN_HAS

void InputSet::CloseAll()
{
    for (Source &source : sources_) {
        if (source.vtable && source.vtable->close && source.handle)
            CallPlugin(source.vtable, [&] { source.vtable->close(source.handle); });
        source.handle = nullptr;
    }
}

void InputSet::Clear()
{
    CloseAll();
    sources_.clear();
    std::lock_guard<std::mutex> lock(mutex_);
    owner_.clear();
}

} // namespace core
