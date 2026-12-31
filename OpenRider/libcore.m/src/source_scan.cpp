#include "core/source_scan.h"

#include "core/outing_types.h"
#include "core/plugin_thread.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>

namespace core {

namespace {

// Seconds since the epoch of a broken-down UTC time (timegm is POSIX;
// Windows has _mkgmtime).
std::time_t TimeFromUtc(std::tm &tm)
{
#ifdef _WIN32
    return _mkgmtime(&tm);
#else
    return timegm(&tm);
#endif
}

// Seconds of a "YYYY-MM-DD HH:MM:SS" time (any fixed zone); NaN if unreadable.
double Seconds(const char *start)
{
    std::tm tm{};
    if (!start || std::sscanf(start, "%d-%d-%d %d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min,
                              &tm.tm_sec) != 6)
        return std::nan("");
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    return static_cast<double>(TimeFromUtc(tm));
}

// `a` and `b` are the same outing recorded twice: started within a minute,
// distances within 15% when both are known.
bool SameOuting(const or_outing &a, const or_outing &b)
{
    const double ta = Seconds(a.start_local), tb = Seconds(b.start_local);
    if (std::isnan(ta) || std::isnan(tb) || std::fabs(ta - tb) > 60.0)
        return false;
    if (std::isnan(a.distance_m) || std::isnan(b.distance_m) || a.distance_m <= 0.0 || b.distance_m <= 0.0)
        return true;
    return std::fabs(a.distance_m - b.distance_m) <= 0.15 * std::max(a.distance_m, b.distance_m);
}

// Applies attribute `key` = `value` to `outing`; unknown ones are ignored.
void Apply(Outing &outing, const std::string &key, const std::string &value)
{
    if (key == OR_ATTRIBUTE_TYPE && !value.empty()) {
        outing.type = TypeOfKey(value);
        outing.confirmed = true;
        outing.type_edited = true;
    } else if (key == OR_ATTRIBUTE_HIDDEN) {
        outing.hidden = value == "1";
    } else if (key == OR_ATTRIBUTE_REMOVED) {
        outing.removed = value;
    }
}

} // namespace

// @impl 0f87-6b36-9001-9e42
SourceScan ScanSource(InputSet &inputs, const TypeCatalog &catalog, size_t source, const std::vector<or_outing> &earlier,
                      const std::function<void(size_t, size_t)> &progress)
{
    SourceScan scan;
    const InputSet::Source &from = inputs.Sources()[source];
    struct Ctx {
        std::vector<or_outing> outings;
        const std::function<void(size_t, size_t)> *progress;
    } ctx{{}, &progress};
    auto cb = [](void *user, const or_outing *o, size_t index, size_t total) -> int {
        Ctx *c = static_cast<Ctx *>(user);
        c->outings.push_back(*o);
        if (*c->progress)
            (*c->progress)(index + 1, total);
        return 0;
    };
    char err[512] = "";
    int rc = 0;
    if (from.vtable && from.vtable->list_outings)
        CallPlugin(from.vtable, [&] { rc = from.vtable->list_outings(from.handle, cb, &ctx, err, sizeof err); });
    scan.complete = rc == 0;
    if (rc != 0)
        scan.error = from.name + ": " + (err[0] ? err : "input plugin failed");
    const openrider::sdk::Result<std::vector<InputSet::Attribute>> attributes = inputs.Attributes(source);
    if (!attributes.Ok())  // the outings are still worth showing
        scan.error += (scan.error.empty() ? "" : "; ") + attributes.error;
    std::map<std::string, std::vector<const InputSet::Attribute *>> by_outing;
    for (const InputSet::Attribute &a : attributes.value)
        by_outing[a.native_id].push_back(&a);

    for (const or_outing &o : ctx.outings) {
        Outing outing{o, catalog.Resolve(from.types, o.source_type, o.fit_sport, o.fit_sub_sport), source,
                      !from.confirm_types};
        if (const auto own = by_outing.find(o.id); own != by_outing.end())
            for (const InputSet::Attribute *a : own->second)
                Apply(outing, a->key, a->value);
        const auto same = std::find_if(earlier.begin(), earlier.end(),
                                       [&](const or_outing &e) { return SameOuting(e, o); });
        if (same != earlier.end()) {
            scan.duplicates.push_back({outing, same->id});
            continue;
        }
        const std::string id = inputs.Assign(o.id, source);
        std::snprintf(outing.raw.id, sizeof outing.raw.id, "%s", id.c_str());
        (outing.hidden || !outing.removed.empty() ? scan.withheld : scan.outings).push_back(outing);
    }
    return scan;
}

} // namespace core
