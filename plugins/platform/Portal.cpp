#include "Portal.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dbus/dbus.h>
#include <dlfcn.h>
#include <memory>
#include <unistd.h>
#include <vector>
#include <xcb/xcb.h>

namespace batteur::platform {

namespace {

    constexpr const char* kService = "org.freedesktop.portal.Desktop";
    constexpr const char* kPath = "/org/freedesktop/portal/desktop";
    constexpr const char* kRequestInterface = "org.freedesktop.portal.Request";

    bool hasSessionBus()
    {
        const char* folder = std::getenv("XDG_RUNTIME_DIR");
        return std::getenv("DBUS_SESSION_BUS_ADDRESS")
            || (folder && access((std::string(folder) + "/bus").c_str(), F_OK) == 0);
    }

    struct Dbus {
#define BATTEUR_DBUS_FUNCTIONS(F)             \
    F(dbus_bus_add_match)                     \
    F(dbus_bus_get_private)                   \
    F(dbus_bus_get_unique_name)               \
    F(dbus_connection_close)                  \
    F(dbus_connection_flush)                  \
    F(dbus_connection_pop_message)            \
    F(dbus_connection_read_write)             \
    F(dbus_connection_send)                   \
    F(dbus_connection_set_exit_on_disconnect) \
    F(dbus_connection_unref)                  \
    F(dbus_message_get_reply_serial)          \
    F(dbus_message_get_type)                  \
    F(dbus_message_has_path)                  \
    F(dbus_message_is_signal)                 \
    F(dbus_message_iter_append_basic)         \
    F(dbus_message_iter_append_fixed_array)   \
    F(dbus_message_iter_close_container)      \
    F(dbus_message_iter_get_arg_type)         \
    F(dbus_message_iter_get_basic)            \
    F(dbus_message_iter_init)                 \
    F(dbus_message_iter_init_append)          \
    F(dbus_message_iter_next)                 \
    F(dbus_message_iter_open_container)       \
    F(dbus_message_iter_recurse)              \
    F(dbus_message_new_method_call)           \
    F(dbus_message_unref)                     \
    F(dbus_threads_init_default)

#define BATTEUR_DECLARE(name) decltype(&::name) name = nullptr;
        BATTEUR_DBUS_FUNCTIONS(BATTEUR_DECLARE)
#undef BATTEUR_DECLARE
        bool loaded = false;

        Dbus()
        {
            void* library = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
            if (!library)
                return;

            loaded = true;
#define BATTEUR_LOAD(name)                                          \
    name = reinterpret_cast<decltype(name)>(dlsym(library, #name)); \
    loaded = loaded && name;
            BATTEUR_DBUS_FUNCTIONS(BATTEUR_LOAD)
#undef BATTEUR_LOAD
            loaded = loaded && this->dbus_threads_init_default();
        }
    };

    const Dbus& dbus()
    {
        static const Dbus instance;
        return instance;
    }

    class Writer {
    public:
        explicit Writer(DBusMessage* message) { dbus().dbus_message_iter_init_append(message, &iter_); }

        void string(const std::string& text)
        {
            const char* data = text.c_str();
            dbus().dbus_message_iter_append_basic(&iter_, DBUS_TYPE_STRING, &data);
        }

        void number(uint32_t value) { dbus().dbus_message_iter_append_basic(&iter_, DBUS_TYPE_UINT32, &value); }

        void boolean(bool value)
        {
            const dbus_bool_t data = value;
            dbus().dbus_message_iter_append_basic(&iter_, DBUS_TYPE_BOOLEAN, &data);
        }

        void bytes(const std::string& text)
        {
            container(DBUS_TYPE_ARRAY, "y", [&](Writer& array) {
                const char* data = text.c_str();
                dbus().dbus_message_iter_append_fixed_array(&array.iter_, DBUS_TYPE_BYTE, &data, static_cast<int>(text.size()) + 1);
            });
        }

        template <class F>
        void container(int type, const char* signature, F&& write)
        {
            Writer inside;
            dbus().dbus_message_iter_open_container(&iter_, type, signature, &inside.iter_);
            write(inside);
            dbus().dbus_message_iter_close_container(&iter_, &inside.iter_);
        }

        template <class F>
        void option(const char* name, const char* signature, F&& write)
        {
            container(DBUS_TYPE_DICT_ENTRY, nullptr, [&](Writer& entry) {
                entry.string(name);
                entry.container(DBUS_TYPE_VARIANT, signature, write);
            });
        }

    private:
        Writer() = default;
        DBusMessageIter iter_ {};
    };

    void addFilters(Writer& options, const std::vector<std::string>& extensions)
    {
        if (extensions.empty())
            return;

        std::vector<std::string> patterns;
        std::string label;
        for (const std::string& ext : extensions) {
            std::string upper = ext;
            std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) {
                return static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c);
            });
            if (!label.empty())
                label += ", ";

            label += "*." + ext;
            patterns.push_back("*." + ext);
            if (upper != ext)
                patterns.push_back("*." + upper);
        }

        const auto writeFilter = [](Writer& filters, const std::string& name, const std::vector<std::string>& pats) {
            filters.container(DBUS_TYPE_STRUCT, nullptr, [&](Writer& item) {
                item.string(name);
                item.container(DBUS_TYPE_ARRAY, "(us)", [&](Writer& list) {
                    for (const std::string& pattern : pats) {
                        list.container(DBUS_TYPE_STRUCT, nullptr, [&](Writer& entry) {
                            entry.number(0);
                            entry.string(pattern);
                        });
                    }
                });
            });
        };

        options.option("filters", "a(sa(us))", [&](Writer& value) {
            value.container(DBUS_TYPE_ARRAY, "(sa(us))", [&](Writer& filters) {
                writeFilter(filters, label, patterns);
                writeFilter(filters, "All files", { "*" });
            });
        });
    }

    std::string parentWindow(void* window)
    {
        if (!window)
            return {};

        char buf[32];
        std::snprintf(buf, sizeof(buf), "x11:%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(window)));
        return buf;
    }

    std::string decodeFileUri(const std::string& uri)
    {
        constexpr const char* kPrefix = "file://";
        if (uri.rfind(kPrefix, 0) != 0)
            return uri;

        std::string out;
        out.reserve(uri.size());
        for (size_t i = std::strlen(kPrefix); i < uri.size(); ++i) {
            if (uri[i] == '%' && i + 2 < uri.size()) {
                auto hex = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    return -1;
                };
                const int hi = hex(uri[i + 1]);
                const int lo = hex(uri[i + 2]);
                if (hi >= 0 && lo >= 0) {
                    out.push_back(static_cast<char>((hi << 4) | lo));
                    i += 2;
                    continue;
                }
            }
            out.push_back(uri[i]);
        }
        return out;
    }

    std::string readResponse(DBusMessageIter* iter)
    {
        if (dbus().dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_UINT32)
            return {};

        uint32_t response = 1;
        dbus().dbus_message_iter_get_basic(iter, &response);
        if (response != 0 || !dbus().dbus_message_iter_next(iter))
            return {};

        if (dbus().dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_ARRAY)
            return {};

        DBusMessageIter dict;
        dbus().dbus_message_iter_recurse(iter, &dict);
        while (dbus().dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
            DBusMessageIter entry;
            dbus().dbus_message_iter_recurse(&dict, &entry);
            const char* key = nullptr;
            if (dbus().dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING) {
                dbus().dbus_message_iter_get_basic(&entry, &key);
                if (key && std::strcmp(key, "uris") == 0 && dbus().dbus_message_iter_next(&entry)
                    && dbus().dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
                    DBusMessageIter variant;
                    dbus().dbus_message_iter_recurse(&entry, &variant);
                    if (dbus().dbus_message_iter_get_arg_type(&variant) == DBUS_TYPE_ARRAY) {
                        DBusMessageIter list;
                        dbus().dbus_message_iter_recurse(&variant, &list);
                        if (dbus().dbus_message_iter_get_arg_type(&list) == DBUS_TYPE_STRING) {
                            const char* uri = nullptr;
                            dbus().dbus_message_iter_get_basic(&list, &uri);
                            if (uri)
                                return decodeFileUri(uri);
                        }
                    }
                }
            }
            dbus().dbus_message_iter_next(&dict);
        }
        return {};
    }

} // namespace

struct PortalDialog::Impl {
    DBusConnection* connection = nullptr;
    dbus_uint32_t serial = 0;
    std::string handle;
    bool shown = false;
    bool finished = false;

    ~Impl()
    {
        if (!connection)
            return;

        if (!finished && !handle.empty()) {
            call(handle, kRequestInterface, "Close", [](Writer&) {});
            dbus().dbus_connection_flush(connection);
        }
        dbus().dbus_connection_close(connection);
        dbus().dbus_connection_unref(connection);
    }

    template <class F>
    dbus_uint32_t call(const std::string& path, const char* interface, const char* method, F&& writeArguments)
    {
        DBusMessage* message = dbus().dbus_message_new_method_call(kService, path.c_str(), interface, method);
        if (!message)
            return 0;

        Writer arguments(message);
        writeArguments(arguments);
        dbus_uint32_t result = 0;
        dbus().dbus_connection_send(connection, message, &result);
        dbus().dbus_message_unref(message);
        return result;
    }

    void addMatch()
    {
        const std::string rule = std::string("type='signal',interface='") + kRequestInterface + "',member='Response',path='" + handle + "'";
        dbus().dbus_bus_add_match(connection, rule.c_str(), nullptr);
    }
};

PortalDialog::PortalDialog(const FileDialog::Request& request)
    : impl_(std::make_unique<Impl>())
{
    if (!hasSessionBus() || !dbus().loaded)
        return;

    impl_->connection = dbus().dbus_bus_get_private(DBUS_BUS_SESSION, nullptr);
    if (!impl_->connection)
        return;

    dbus().dbus_connection_set_exit_on_disconnect(impl_->connection, FALSE);

    static std::atomic<unsigned> counter { 0 };
    const std::string token = "batteur" + std::to_string(++counter);
    const char* name = dbus().dbus_bus_get_unique_name(impl_->connection);
    if (!name || name[0] != ':')
        return;

    std::string sender = name + 1;
    std::replace(sender.begin(), sender.end(), '.', '_');
    impl_->handle = std::string(kPath) + "/request/" + sender + "/" + token;
    impl_->addMatch();

    const bool save = request.kind == FileDialog::Kind::Save;
    impl_->serial = impl_->call(kPath, "org.freedesktop.portal.FileChooser", save ? "SaveFile" : "OpenFile", [&](Writer& arguments) {
        arguments.string(parentWindow(request.window));
        arguments.string(request.title);
        arguments.container(DBUS_TYPE_ARRAY, "{sv}", [&](Writer& options) {
            options.option("handle_token", "s", [&](Writer& value) { value.string(token); });
            if (request.kind == FileDialog::Kind::Folder)
                options.option("directory", "b", [](Writer& value) { value.boolean(true); });
            else if (!request.extensions.empty())
                addFilters(options, request.extensions);

            if (!request.folder.empty())
                options.option("current_folder", "ay", [&](Writer& value) { value.bytes(request.folder); });
        });
    });
}

PortalDialog::~PortalDialog() = default;

PortalDialog::State PortalDialog::update()
{
    if (!impl_->connection || impl_->serial == 0)
        return State::Unavailable;

    if (!dbus().dbus_connection_read_write(impl_->connection, 0))
        return impl_->shown ? State::Closed : State::Unavailable;

    State state = State::Open;
    while (DBusMessage* message = state == State::Open ? dbus().dbus_connection_pop_message(impl_->connection) : nullptr) {
        DBusMessageIter iter;
        const bool hasArguments = dbus().dbus_message_iter_init(message, &iter);
        const int type = dbus().dbus_message_get_type(message);
        if (dbus().dbus_message_get_reply_serial(message) == impl_->serial) {
            if (type == DBUS_MESSAGE_TYPE_ERROR) {
                state = State::Unavailable;
                impl_->finished = true;
            } else if (type == DBUS_MESSAGE_TYPE_METHOD_RETURN) {
                impl_->shown = true;
                if (hasArguments && dbus().dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_OBJECT_PATH) {
                    const char* handle = nullptr;
                    dbus().dbus_message_iter_get_basic(&iter, &handle);
                    if (handle && impl_->handle != handle) {
                        impl_->handle = handle;
                        impl_->addMatch();
                    }
                }
            }
        } else if (dbus().dbus_message_is_signal(message, kRequestInterface, "Response")
            && dbus().dbus_message_has_path(message, impl_->handle.c_str())) {
            state = State::Closed;
            impl_->finished = true;
            path_ = hasArguments ? readResponse(&iter) : "";
        }
        dbus().dbus_message_unref(message);
    }
    return state;
}

} // namespace batteur::platform
