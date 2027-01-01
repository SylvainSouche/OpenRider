#include <openrider/provider/garmin_summary.h>

#include <cJSON.h>

#include <cmath>
#include <cstdint>
#include <cstdio>

namespace openrider::provider {

namespace {

// The number `key` of `obj`, NaN if it has none.
double JsonNumber(const cJSON *obj, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(v) ? v->valuedouble : NAN;
}

} // namespace

void ApplyGarminSummary(const std::string &summary, or_outing &o)
{
    cJSON *root = cJSON_Parse(summary.c_str());
    if (!root)
        return;
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(root, "activityType");
    const cJSON *key = cJSON_GetObjectItemCaseSensitive(type, "typeKey");
    if (cJSON_IsString(key))
        std::snprintf(o.source_type, sizeof o.source_type, "%s", key->valuestring);
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "activityName");
    if (cJSON_IsString(name) && name->valuestring[0])
        std::snprintf(o.name, sizeof o.name, "%s", name->valuestring);

    struct { const char *key; double *dst; } nums[] = {
        {"duration", &o.duration_s},      {"movingDuration", &o.moving_s},
        {"distance", &o.distance_m},      {"elevationGain", &o.ascent_m},
        {"elevationLoss", &o.descent_m},  {"averageSpeed", &o.avg_speed_ms},
        {"maxSpeed", &o.max_speed_ms},    {"minElevation", &o.min_alt_m},
        {"maxElevation", &o.max_alt_m},   {"averageTemperature", &o.avg_temp_c},
        {"minTemperature", &o.min_temp_c}, {"maxTemperature", &o.max_temp_c},
        {"calories", &o.calories},        {"aerobicTrainingEffect", &o.aerobic_te},
        {"anaerobicTrainingEffect", &o.anaerobic_te},
    };
    for (auto &n : nums) {
        const double v = JsonNumber(root, n.key);
        if (!std::isnan(v))
            *n.dst = v;
    }
    const double ahr = JsonNumber(root, "averageHR");
    const double mhr = JsonNumber(root, "maxHR");
    if (!std::isnan(ahr))
        o.avg_hr = static_cast<int32_t>(std::lround(ahr));
    if (!std::isnan(mhr))
        o.max_hr = static_cast<int32_t>(std::lround(mhr));
    cJSON_Delete(root);
}

} // namespace openrider::provider
