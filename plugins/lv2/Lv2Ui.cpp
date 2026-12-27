#include "../ui/Editor.h"
#include "Lv2UiBridge.h"
#include "Lv2Uris.h"
#include <cstring>
#include <lv2/core/lv2_util.h>
#include <lv2/ui/ui.h>
#include <lv2/urid/urid.h>
#include <memory>

namespace batteur::lv2 {
namespace {

    constexpr const char* kUiUri = "https://github.com/paulfd/batteur#ui";

    struct UiInstance {
        std::unique_ptr<Lv2UiBridge> bridge;
        ui::EditorState state;
        std::unique_ptr<ui::Editor> editor;
        const LV2UI_Resize* resize = nullptr;

        ~UiInstance()
        {
            if (bridge)
                bridge->setUiActive(false);

            editor.reset();
            bridge.reset();
        }
    };

    LV2UI_Handle instantiate(
        const LV2UI_Descriptor*,
        const char* pluginUri,
        const char*,
        LV2UI_Write_Function write,
        LV2UI_Controller controller,
        LV2UI_Widget* widget,
        const LV2_Feature* const* features)
    {
        if (!pluginUri || std::strcmp(pluginUri, kPluginUri) != 0)
            return nullptr;

        LV2_URID_Map* map = nullptr;
        void* parent = nullptr;
        const LV2UI_Touch* touch = nullptr;
        const LV2UI_Resize* resize = nullptr;
        const char* missing = lv2_features_query(features,
            LV2_URID__map, &map, true,
            LV2_UI__parent, &parent, true,
            LV2_UI__touch, &touch, false,
            LV2_UI__resize, &resize, false,
            static_cast<const char*>(nullptr));
        if (missing || !ui::Editor::supported())
            return nullptr;

        auto instance = std::make_unique<UiInstance>();
        instance->resize = resize;
        instance->bridge = std::make_unique<Lv2UiBridge>(map, write, controller, touch);
        instance->editor = std::make_unique<ui::Editor>(*instance->bridge, instance->state);
        instance->editor->onResizeRequest = [self = instance.get()] {
            if (!self->resize || !self->resize->ui_resize)
                return true;

            return self->resize->ui_resize(self->resize->handle,
                static_cast<int>(self->editor->width()),
                static_cast<int>(self->editor->height())) == 0;
        };
        if (instance->resize && instance->resize->ui_resize)
            instance->editor->onResizeRequest();

        if (!instance->editor->attach(parent))
            return nullptr;

        instance->bridge->setUiActive(true);
        instance->bridge->requestSnapshot();
        *widget = instance->editor->nativeWindow();
        return instance.release();
    }

    void cleanup(LV2UI_Handle handle)
    {
        delete static_cast<UiInstance*>(handle);
    }

    void portEvent(LV2UI_Handle handle, uint32_t port, uint32_t size, uint32_t format, const void* data)
    {
        static_cast<UiInstance*>(handle)->bridge->portEvent(port, size, format, data);
    }

    const void* extensionData(const char* uri)
    {
        static const LV2UI_Idle_Interface kIdle = {
            [](LV2UI_Handle handle) -> int {
                auto* self = static_cast<UiInstance*>(handle);
                if (self->editor)
                    self->editor->processEvents();

                return 0;
            }
        };
        static const LV2UI_Resize kResize = {
            nullptr,
            [](LV2UI_Feature_Handle handle, int width, int height) -> int {
                if (width <= 0 || height <= 0)
                    return 1;

                static_cast<UiInstance*>(handle)->editor->setSize(
                    static_cast<uint32_t>(width), static_cast<uint32_t>(height));
                return 0;
            }
        };
        if (!std::strcmp(uri, LV2_UI__idleInterface))
            return &kIdle;

        if (!std::strcmp(uri, LV2_UI__resize))
            return &kResize;

        return nullptr;
    }

} // namespace
} // namespace batteur::lv2

LV2_SYMBOL_EXPORT const LV2UI_Descriptor* lv2ui_descriptor(uint32_t index)
{
    static const LV2UI_Descriptor kDescriptor = {
        batteur::lv2::kUiUri,
        batteur::lv2::instantiate,
        batteur::lv2::cleanup,
        batteur::lv2::portEvent,
        batteur::lv2::extensionData
    };
    return index == 0 ? &kDescriptor : nullptr;
}
