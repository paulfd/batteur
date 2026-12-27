#include "Lv2Plugin.h"
#include <cstdlib>
#include <cstring>
#include <lv2/core/lv2_util.h>

namespace batteur::lv2 {
namespace {

    class PathMapper {
    public:
        explicit PathMapper(const LV2_Feature* const* features)
            : map_(static_cast<LV2_State_Map_Path*>(lv2_features_data(features, LV2_STATE__mapPath)))
            , free_(static_cast<LV2_State_Free_Path*>(lv2_features_data(features, LV2_STATE__freePath)))
        {
        }

        bool toSession(std::string& path) const { return !map_ || convert(map_->abstract_path, path); }
        bool toMachine(std::string& path) const { return !map_ || convert(map_->absolute_path, path); }

    private:
        bool convert(char* (*fn)(LV2_State_Map_Path_Handle, const char*), std::string& path) const
        {
            if (!fn)
                return false;

            char* converted = fn(map_->handle, path.c_str());
            if (!converted)
                return false;

            path = converted;
            if (free_ && free_->free_path)
                free_->free_path(free_->handle, converted);
            else
                std::free(converted);

            return true;
        }

        LV2_State_Map_Path* const map_;
        LV2_State_Free_Path* const free_;
    };

} // namespace

LV2_State_Status Lv2Plugin::save(
    LV2_State_Store_Function store,
    LV2_State_Handle handle,
    const LV2_Feature* const* features) const
{
    std::string path = statePathToSave();
    if (path.empty())
        return LV2_STATE_SUCCESS;

    const PathMapper mapper(features);
    if (!mapper.toSession(path))
        return LV2_STATE_ERR_UNKNOWN;

    constexpr uint32_t flags = LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE;
    return store(
        handle,
        uris_.beatDescription,
        path.c_str(),
        path.size() + 1,
        uris_.atomPath,
        flags);
}

LV2_State_Status Lv2Plugin::restore(
    LV2_State_Retrieve_Function retrieve,
    LV2_State_Handle handle,
    const LV2_Feature* const* features)
{
    size_t size = 0;
    uint32_t type = 0;
    uint32_t flags = 0;
    const void* value = retrieve(handle, uris_.beatDescription, &size, &type, &flags);
    if (!value || size == 0)
        return LV2_STATE_SUCCESS;

    if (type != uris_.atomPath && type != uris_.atomString)
        return LV2_STATE_ERR_BAD_TYPE;

    const char* text = static_cast<const char*>(value);
    std::string path(text, strnlen(text, size));
    if (path.empty())
        return LV2_STATE_SUCCESS;

    const PathMapper mapper(features);
    if (!mapper.toMachine(path))
        return LV2_STATE_ERR_UNKNOWN;

    setPendingRestorePath(path);
    core_->requestLoadFile(path);
    sessionToLoad_.store(true, std::memory_order_release);
    return LV2_STATE_SUCCESS;
}

} // namespace batteur::lv2
