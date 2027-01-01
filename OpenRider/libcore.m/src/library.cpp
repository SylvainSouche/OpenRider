#include "core/library.h"

#include <map>

namespace core {

Library::~Library() { Wait(); }

void Library::Wait()
{
    if (worker_.joinable())
        worker_.join();
}

void Library::StartScan(InputSet *inputs, const TypeCatalog *catalog, OutingIndex *index)
{
    if (scanning_.load())
        return;
    if (worker_.joinable())
        worker_.join();
    done_ = 0;
    total_ = 0;
    hidden_ = 0;
    error_.clear();
    duplicates_.clear();
    inputs->BeginScan();
    scanning_ = true;
    worker_ = std::thread(&Library::Run, this, inputs, catalog, index);
}

std::vector<DuplicateOuting> Library::Duplicates()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return duplicates_;
}

float Library::Progress() const
{
    const size_t t = total_.load();
    return t == 0 ? -1.0f : static_cast<float>(done_.load()) / static_cast<float>(t);
}

std::string Library::Take(std::vector<Outing> &out)
{
    std::lock_guard<std::mutex> lock(mutex_);
    out.insert(out.end(), pending_.begin(), pending_.end());
    pending_.clear();
    return scanning_.load() ? std::string() : error_;
}

// @impl 0f87-6b36-9001-9e42
void Library::Run(InputSet *inputs, const TypeCatalog *catalog, OutingIndex *index)
{
    // By person, the outings of the sources already read: two people out
    // together recorded two outings, not the same one twice.
    std::map<std::string, std::vector<or_outing>> earlier;
    size_t counted = 0;  // outings announced by those sources
    for (size_t s = 0; s < inputs->Sources().size(); ++s) {
        const InputSet::Source &source = inputs->Sources()[s];
        size_t announced = 0;
        SourceScan scan = ScanSource(*inputs, *catalog, s, earlier[source.person], [&](size_t done, size_t total) {
            announced = total;
            total_ = counted + total;
            done_ = counted + done;
        });
        hidden_ += scan.duplicates.size();
        for (const Outing &outing : scan.outings)
            earlier[source.person].push_back(outing.raw);
        for (const Outing &outing : scan.withheld)
            if (outing.hidden)  // hidden: so is its duplicate; gone from here only: the duplicate shows
                earlier[source.person].push_back(outing.raw);
        counted += announced;
        // Through the combined table; if it fails, the outings as read.
        const openrider::sdk::Status stored = index->Replace(*inputs, s, scan);
        const openrider::sdk::Result<std::vector<Outing>> listed =
            stored.Ok() ? index->Outings(source, s) : openrider::sdk::Result<std::vector<Outing>>::Failure(stored.error);
        std::string error = scan.error;
        if (!listed.Ok())
            error += (error.empty() ? "" : "; ") + listed.error;
        const std::vector<Outing> &outings = listed.Ok() ? listed.value : scan.outings;
        std::lock_guard<std::mutex> lock(mutex_);
        duplicates_.insert(duplicates_.end(), scan.duplicates.begin(), scan.duplicates.end());
        pending_.insert(pending_.end(), outings.begin(), outings.end());
        if (!error.empty())
            error_ += (error_.empty() ? "" : "; ") + error;
    }
    scanning_ = false;
}

} // namespace core
