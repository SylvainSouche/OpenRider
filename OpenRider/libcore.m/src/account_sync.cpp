#include "core/account_sync.h"

namespace core {

AccountSync::~AccountSync() { Stop(); }

void AccountSync::Stop()
{
    stop_ = true;
    if (worker_.joinable())
        worker_.join();
}

void AccountSync::Start(const InputSet *inputs)
{
    if (running_.load())
        return;
    if (worker_.joinable())
        worker_.join();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        states_.assign(inputs->Sources().size(), SyncState{});
        for (size_t s = 0; s < states_.size(); ++s)
            if (inputs->CanSync(s))
                states_[s].phase = SyncPhase::Waiting;
    }
    stop_ = false;
    running_ = true;
    worker_ = std::thread(&AccountSync::Run, this, inputs);
}

std::vector<SyncState> AccountSync::States() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return states_;
}

void AccountSync::Run(const InputSet *inputs)
{
    for (size_t s = 0; s < inputs->Sources().size(); ++s) {
        if (!inputs->CanSync(s))
            continue;
        openrider::sdk::Status synced;
        if (!stop_.load()) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                states_[s].phase = SyncPhase::Running;
            }
            synced = inputs->Sync(s, [&](size_t done, size_t total, const std::string &text) {
                std::lock_guard<std::mutex> lock(mutex_);
                states_[s].done = done;
                states_[s].total = total;
                states_[s].text = text;
                return !stop_.load();
            });
        }
        std::lock_guard<std::mutex> lock(mutex_);
        SyncState &state = states_[s];
        state.phase = synced.Ok() && state.phase == SyncPhase::Running ? SyncPhase::Done
                      : stop_.load()                                  ? SyncPhase::Stopped
                                                                      : SyncPhase::Failed;
        state.error = state.phase == SyncPhase::Failed ? synced.error : "";
    }
    running_ = false;
}

} // namespace core
