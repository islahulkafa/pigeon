#include "ui/platform/linux_dbus.hpp"

#include "ui/platform/ui_window.hpp"

#include <dbus/dbus.h>

#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <format>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace pigeon {
namespace {

struct DBusErrorGuard {
    DBusError err;
    DBusErrorGuard() noexcept { dbus_error_init(&err); }
    ~DBusErrorGuard() noexcept { dbus_error_free(&err); }
    DBusErrorGuard(const DBusErrorGuard&) = delete;
    DBusErrorGuard& operator=(const DBusErrorGuard&) = delete;
};

struct DBusMsgDeleter {
    void operator()(DBusMessage* m) const noexcept {
        if (m != nullptr) {
            dbus_message_unref(m);
        }
    }
};
using DBusMsgPtr = std::unique_ptr<DBusMessage, DBusMsgDeleter>;

struct DBusConnDeleter {
    void operator()(DBusConnection* c) const noexcept {
        if (c != nullptr) {
            dbus_connection_close(c);
            dbus_connection_unref(c);
        }
    }
};
using DBusConnPtr = std::unique_ptr<DBusConnection, DBusConnDeleter>;

[[nodiscard]] std::string PercentEncodeFileUri(const std::filesystem::path& path) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    const auto u8 = path.u8string();
    std::string out = "file://";
    out.reserve(out.size() + u8.size());
    for (const auto ch : u8) {
        const auto c = static_cast<unsigned char>(ch);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '/' || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4U]);
            out.push_back(kHex[c & 0x0FU]);
        }
    }
    return out;
}

void AppendVariantString(DBusMessageIter* dict, const char* key, const char* value) {
    DBusMessageIter entry{};
    DBusMessageIter variant{};
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &value);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

void AppendVariantBool(DBusMessageIter* dict, const char* key, dbus_bool_t value) {
    DBusMessageIter entry{};
    DBusMessageIter variant{};
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &value);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

void AppendVariantInt32(DBusMessageIter* dict, const char* key, dbus_int32_t value) {
    DBusMessageIter entry{};
    DBusMessageIter variant{};
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "i", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_INT32, &value);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

void AppendVariantObjectPath(DBusMessageIter* iter, const char* path) {
    DBusMessageIter variant{};
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "o", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_OBJECT_PATH, &path);
    dbus_message_iter_close_container(iter, &variant);
}

void AppendVariantStringVal(DBusMessageIter* iter, const char* val) {
    DBusMessageIter variant{};
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "s", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &val);
    dbus_message_iter_close_container(iter, &variant);
}

void AppendVariantBoolVal(DBusMessageIter* iter, dbus_bool_t val) {
    DBusMessageIter variant{};
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "b", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &val);
    dbus_message_iter_close_container(iter, &variant);
}

// Minimal 16x16 ARGB32 icon for StatusNotifierItem fallback
std::array<std::uint8_t, 16 * 16 * 4> BuildTrayIconArgb() noexcept {
    std::array<std::uint8_t, 16 * 16 * 4> buf{};
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const float dx = static_cast<float>(x) - 7.5F;
            const float dy = static_cast<float>(y) - 7.5F;
            const float d2 = dx * dx + dy * dy;
            const std::size_t idx = static_cast<std::size_t>((y * 16 + x) * 4);
            if (d2 <= 49.0F) {
                buf[idx + 0] = 0xFFU; // A
                buf[idx + 1] = 0x1CU; // R
                buf[idx + 2] = 0x71U; // G
                buf[idx + 3] = 0xD8U; // B
            }
        }
    }
    return buf;
}

void AppendIconPixmapArray(DBusMessageIter* iter) {
    static const auto kPixels = BuildTrayIconArgb();
    DBusMessageIter arr{};
    dbus_message_iter_open_container(iter, DBUS_TYPE_ARRAY, "(iiay)", &arr);
    DBusMessageIter st{};
    dbus_message_iter_open_container(&arr, DBUS_TYPE_STRUCT, nullptr, &st);
    const dbus_int32_t w = 16;
    const dbus_int32_t h = 16;
    dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &w);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &h);
    DBusMessageIter bytes{};
    dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "y", &bytes);
    const auto* ptr = kPixels.data();
    dbus_message_iter_append_fixed_array(&bytes, DBUS_TYPE_BYTE, &ptr,
                                         static_cast<int>(kPixels.size()));
    dbus_message_iter_close_container(&st, &bytes);
    dbus_message_iter_close_container(&arr, &st);
    dbus_message_iter_close_container(iter, &arr);
}

constexpr const char* kSniIntrospectionXml =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\" "
    "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
    "<node>\n"
    "  <interface name=\"org.kde.StatusNotifierItem\">\n"
    "    <property name=\"Category\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"Id\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"Title\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"Status\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"IconName\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"IconPixmap\" type=\"a(iiay)\" access=\"read\"/>\n"
    "    <property name=\"Menu\" type=\"o\" access=\"read\"/>\n"
    "    <property name=\"ItemIsMenu\" type=\"b\" access=\"read\"/>\n"
    "    <method name=\"Activate\">\n"
    "      <arg name=\"x\" type=\"i\" direction=\"in\"/>\n"
    "      <arg name=\"y\" type=\"i\" direction=\"in\"/>\n"
    "    </method>\n"
    "    <method name=\"SecondaryActivate\">\n"
    "      <arg name=\"x\" type=\"i\" direction=\"in\"/>\n"
    "      <arg name=\"y\" type=\"i\" direction=\"in\"/>\n"
    "    </method>\n"
    "    <method name=\"ContextMenu\">\n"
    "      <arg name=\"x\" type=\"i\" direction=\"in\"/>\n"
    "      <arg name=\"y\" type=\"i\" direction=\"in\"/>\n"
    "    </method>\n"
    "  </interface>\n"
    "  <interface name=\"org.freedesktop.DBus.Properties\">\n"
    "    <method name=\"Get\">\n"
    "      <arg name=\"interface\" type=\"s\" direction=\"in\"/>\n"
    "      <arg name=\"property\" type=\"s\" direction=\"in\"/>\n"
    "      <arg name=\"value\" type=\"v\" direction=\"out\"/>\n"
    "    </method>\n"
    "    <method name=\"GetAll\">\n"
    "      <arg name=\"interface\" type=\"s\" direction=\"in\"/>\n"
    "      <arg name=\"properties\" type=\"a{sv}\" direction=\"out\"/>\n"
    "    </method>\n"
    "  </interface>\n"
    "  <interface name=\"org.freedesktop.DBus.Introspectable\">\n"
    "    <method name=\"Introspect\">\n"
    "      <arg name=\"xml\" type=\"s\" direction=\"out\"/>\n"
    "    </method>\n"
    "  </interface>\n"
    "</node>\n";

constexpr const char* kDbusMenuIntrospectionXml =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\" "
    "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
    "<node>\n"
    "  <interface name=\"com.canonical.dbusmenu\">\n"
    "    <property name=\"Version\" type=\"u\" access=\"read\"/>\n"
    "    <property name=\"TextDirection\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"Status\" type=\"s\" access=\"read\"/>\n"
    "    <method name=\"GetLayout\">\n"
    "      <arg name=\"parentId\" type=\"i\" direction=\"in\"/>\n"
    "      <arg name=\"recursionDepth\" type=\"i\" direction=\"in\"/>\n"
    "      <arg name=\"propertyNames\" type=\"as\" direction=\"in\"/>\n"
    "      <arg name=\"revision\" type=\"u\" direction=\"out\"/>\n"
    "      <arg name=\"layout\" type=\"(ia{sv}av)\" direction=\"out\"/>\n"
    "    </method>\n"
    "    <method name=\"Event\">\n"
    "      <arg name=\"id\" type=\"i\" direction=\"in\"/>\n"
    "      <arg name=\"eventId\" type=\"s\" direction=\"in\"/>\n"
    "      <arg name=\"data\" type=\"v\" direction=\"in\"/>\n"
    "      <arg name=\"timestamp\" type=\"u\" direction=\"in\"/>\n"
    "    </method>\n"
    "    <method name=\"AboutToShow\">\n"
    "      <arg name=\"id\" type=\"i\" direction=\"in\"/>\n"
    "      <arg name=\"needUpdate\" type=\"b\" direction=\"out\"/>\n"
    "    </method>\n"
    "    <signal name=\"LayoutUpdated\">\n"
    "      <arg name=\"revision\" type=\"u\"/>\n"
    "      <arg name=\"parent\" type=\"i\"/>\n"
    "    </signal>\n"
    "  </interface>\n"
    "  <interface name=\"org.freedesktop.DBus.Introspectable\">\n"
    "    <method name=\"Introspect\">\n"
    "      <arg name=\"xml\" type=\"s\" direction=\"out\"/>\n"
    "    </method>\n"
    "  </interface>\n"
    "</node>\n";

} // namespace

struct LinuxDbusService::Impl {
    LinuxDbusCallbacks callbacks;
    DBusConnPtr conn;
    std::jthread worker;
    std::atomic<bool> stop_requested{false};

    std::mutex mu;
    std::unordered_map<std::string, std::uint32_t> tag_to_id;
    std::unordered_map<std::uint32_t, std::string> id_to_default_action;
    std::unordered_map<std::uint32_t, std::string> id_to_tag;
    bool tray_discoverable{true};
    std::uint32_t menu_revision{1};
    std::uint32_t inhibit_cookie{0};
    std::string sni_bus_name;

    void DispatchLoop() {
        while (!stop_requested.load(std::memory_order_acquire)) {
            if (!dbus_connection_read_write_dispatch(conn.get(), 50)) {
                break;
            }
        }
    }

    static DBusHandlerResult SignalFilter(DBusConnection*, DBusMessage* msg, void* user_data) {
        auto* self = static_cast<Impl*>(user_data);
        if (self == nullptr || msg == nullptr) {
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        }
        if (dbus_message_is_signal(msg, "org.freedesktop.Notifications", "ActionInvoked")) {
            dbus_uint32_t id = 0;
            const char* action_key = nullptr;
            if (dbus_message_get_args(msg, nullptr, DBUS_TYPE_UINT32, &id, DBUS_TYPE_STRING,
                                      &action_key, DBUS_TYPE_INVALID) != FALSE &&
                action_key != nullptr) {
                std::string resolved;
                {
                    std::scoped_lock lock(self->mu);
                    if (std::string_view(action_key) == "default") {
                        if (auto it = self->id_to_default_action.find(id);
                            it != self->id_to_default_action.end()) {
                            resolved = it->second;
                        }
                    } else {
                        resolved = action_key;
                    }
                }
                if (!resolved.empty() && self->callbacks.on_toast_action) {
                    self->callbacks.on_toast_action(std::move(resolved));
                }
            }
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (dbus_message_is_signal(msg, "org.freedesktop.Notifications", "NotificationClosed")) {
            dbus_uint32_t id = 0;
            dbus_uint32_t reason = 0;
            if (dbus_message_get_args(msg, nullptr, DBUS_TYPE_UINT32, &id, DBUS_TYPE_UINT32,
                                      &reason, DBUS_TYPE_INVALID) != FALSE) {
                std::scoped_lock lock(self->mu);
                self->id_to_default_action.erase(id);
                if (auto it = self->id_to_tag.find(id); it != self->id_to_tag.end()) {
                    self->tag_to_id.erase(it->second);
                    self->id_to_tag.erase(it);
                }
            }
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (dbus_message_is_signal(msg, "org.freedesktop.portal.Settings", "SettingChanged")) {
            const char* ns = nullptr;
            const char* key = nullptr;
            if (dbus_message_get_args(msg, nullptr, DBUS_TYPE_STRING, &ns, DBUS_TYPE_STRING, &key,
                                      DBUS_TYPE_INVALID) != FALSE &&
                ns != nullptr && key != nullptr) {
                if (std::string_view(ns) == "org.freedesktop.appearance" &&
                    std::string_view(key) == "color-scheme") {
                    if (self->callbacks.on_theme_changed) {
                        self->callbacks.on_theme_changed();
                    }
                }
            }
        }
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    static DBusHandlerResult SniObjectHandler(DBusConnection* c, DBusMessage* msg, void* user_data) {
        auto* self = static_cast<Impl*>(user_data);
        if (self == nullptr || msg == nullptr) {
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        }
        if (dbus_message_is_method_call(msg, "org.freedesktop.DBus.Introspectable", "Introspect")) {
            DBusMsgPtr reply(dbus_message_new_method_return(msg));
            if (reply) {
                const char* xml = kSniIntrospectionXml;
                dbus_message_append_args(reply.get(), DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID);
                dbus_connection_send(c, reply.get(), nullptr);
            }
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (dbus_message_is_method_call(msg, "org.freedesktop.DBus.Properties", "Get")) {
            const char* iface = nullptr;
            const char* prop = nullptr;
            if (dbus_message_get_args(msg, nullptr, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING,
                                      &prop, DBUS_TYPE_INVALID) != FALSE &&
                prop != nullptr) {
                DBusMsgPtr reply(dbus_message_new_method_return(msg));
                DBusMessageIter it{};
                dbus_message_iter_init_append(reply.get(), &it);
                const std::string_view p(prop);
                if (p == "Category") {
                    AppendVariantStringVal(&it, "ApplicationStatus");
                } else if (p == "Id") {
                    AppendVariantStringVal(&it, "pigeon");
                } else if (p == "Title") {
                    AppendVariantStringVal(&it, "Pigeon");
                } else if (p == "Status") {
                    AppendVariantStringVal(&it, "Active");
                } else if (p == "IconName") {
                    AppendVariantStringVal(&it, "");
                } else if (p == "Menu") {
                    AppendVariantObjectPath(&it, "/MenuBar");
                } else if (p == "ItemIsMenu") {
                    AppendVariantBoolVal(&it, FALSE);
                } else if (p == "IconPixmap") {
                    DBusMessageIter var{};
                    dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "a(iiay)", &var);
                    AppendIconPixmapArray(&var);
                    dbus_message_iter_close_container(&it, &var);
                } else {
                    DBusMsgPtr err(dbus_message_new_error(
                        msg, DBUS_ERROR_UNKNOWN_PROPERTY, "Unknown property"));
                    dbus_connection_send(c, err.get(), nullptr);
                    return DBUS_HANDLER_RESULT_HANDLED;
                }
                dbus_connection_send(c, reply.get(), nullptr);
                return DBUS_HANDLER_RESULT_HANDLED;
            }
        }
        if (dbus_message_is_method_call(msg, "org.freedesktop.DBus.Properties", "GetAll")) {
            DBusMsgPtr reply(dbus_message_new_method_return(msg));
            DBusMessageIter it{};
            DBusMessageIter dict{};
            dbus_message_iter_init_append(reply.get(), &it);
            dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
            AppendVariantString(&dict, "Category", "ApplicationStatus");
            AppendVariantString(&dict, "Id", "pigeon");
            AppendVariantString(&dict, "Title", "Pigeon");
            AppendVariantString(&dict, "Status", "Active");
            AppendVariantString(&dict, "IconName", "");
            AppendVariantBool(&dict, "ItemIsMenu", FALSE);
            {
                DBusMessageIter entry{};
                DBusMessageIter var{};
                const char* k = "Menu";
                const char* mp = "/MenuBar";
                dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
                dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &k);
                dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "o", &var);
                dbus_message_iter_append_basic(&var, DBUS_TYPE_OBJECT_PATH, &mp);
                dbus_message_iter_close_container(&entry, &var);
                dbus_message_iter_close_container(&dict, &entry);
            }
            {
                DBusMessageIter entry{};
                DBusMessageIter var{};
                const char* k = "IconPixmap";
                dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
                dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &k);
                dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "a(iiay)", &var);
                AppendIconPixmapArray(&var);
                dbus_message_iter_close_container(&entry, &var);
                dbus_message_iter_close_container(&dict, &entry);
            }
            dbus_message_iter_close_container(&it, &dict);
            dbus_connection_send(c, reply.get(), nullptr);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (dbus_message_is_method_call(msg, "org.kde.StatusNotifierItem", "Activate") ||
            dbus_message_is_method_call(msg, "org.kde.StatusNotifierItem", "SecondaryActivate")) {
            DBusMsgPtr reply(dbus_message_new_method_return(msg));
            dbus_connection_send(c, reply.get(), nullptr);
            if (self->callbacks.on_tray_activate) {
                self->callbacks.on_tray_activate();
            }
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (dbus_message_is_method_call(msg, "org.kde.StatusNotifierItem", "ContextMenu")) {
            DBusMsgPtr reply(dbus_message_new_method_return(msg));
            dbus_connection_send(c, reply.get(), nullptr);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    static void AppendMenuItemVariant(DBusMessageIter* arr, dbus_int32_t id,
                                      const char* label, const char* type,
                                      const char* toggle_type, dbus_int32_t toggle_state) {
        DBusMessageIter var{};
        DBusMessageIter st{};
        DBusMessageIter props{};
        DBusMessageIter children{};
        dbus_message_iter_open_container(arr, DBUS_TYPE_VARIANT, "(ia{sv}av)", &var);
        dbus_message_iter_open_container(&var, DBUS_TYPE_STRUCT, nullptr, &st);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &id);
        dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "{sv}", &props);
        if (type != nullptr) {
            AppendVariantString(&props, "type", type);
        }
        if (label != nullptr) {
            AppendVariantString(&props, "label", label);
        }
        if (toggle_type != nullptr) {
            AppendVariantString(&props, "toggle-type", toggle_type);
            AppendVariantInt32(&props, "toggle-state", toggle_state);
        }
        AppendVariantBool(&props, "enabled", TRUE);
        AppendVariantBool(&props, "visible", TRUE);
        dbus_message_iter_close_container(&st, &props);
        dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "v", &children);
        dbus_message_iter_close_container(&st, &children);
        dbus_message_iter_close_container(&var, &st);
        dbus_message_iter_close_container(arr, &var);
    }

    static DBusHandlerResult MenuObjectHandler(DBusConnection* c, DBusMessage* msg, void* user_data) {
        auto* self = static_cast<Impl*>(user_data);
        if (self == nullptr || msg == nullptr) {
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        }
        if (dbus_message_is_method_call(msg, "org.freedesktop.DBus.Introspectable", "Introspect")) {
            DBusMsgPtr reply(dbus_message_new_method_return(msg));
            const char* xml = kDbusMenuIntrospectionXml;
            dbus_message_append_args(reply.get(), DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID);
            dbus_connection_send(c, reply.get(), nullptr);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (dbus_message_is_method_call(msg, "com.canonical.dbusmenu", "GetLayout")) {
            bool disc = true;
            dbus_uint32_t rev = 1;
            {
                std::scoped_lock lock(self->mu);
                disc = self->tray_discoverable;
                rev = self->menu_revision;
            }
            DBusMsgPtr reply(dbus_message_new_method_return(msg));
            DBusMessageIter it{};
            dbus_message_iter_init_append(reply.get(), &it);
            dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &rev);
            DBusMessageIter root{};
            DBusMessageIter props{};
            DBusMessageIter children{};
            dbus_message_iter_open_container(&it, DBUS_TYPE_STRUCT, nullptr, &root);
            const dbus_int32_t root_id = 0;
            dbus_message_iter_append_basic(&root, DBUS_TYPE_INT32, &root_id);
            dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &props);
            AppendVariantString(&props, "children-display", "submenu");
            dbus_message_iter_close_container(&root, &props);
            dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "v", &children);
            AppendMenuItemVariant(&children, 1, "Show Pigeon", nullptr, nullptr, 0);
            AppendMenuItemVariant(&children, 2, "Discoverable", nullptr, "checkmark", disc ? 1 : 0);
            AppendMenuItemVariant(&children, 3, nullptr, "separator", nullptr, 0);
            AppendMenuItemVariant(&children, 4, "Exit", nullptr, nullptr, 0);
            dbus_message_iter_close_container(&root, &children);
            dbus_message_iter_close_container(&it, &root);
            dbus_connection_send(c, reply.get(), nullptr);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (dbus_message_is_method_call(msg, "com.canonical.dbusmenu", "Event")) {
            dbus_int32_t id = 0;
            const char* event_id = nullptr;
            if (dbus_message_get_args(msg, nullptr, DBUS_TYPE_INT32, &id, DBUS_TYPE_STRING,
                                      &event_id, DBUS_TYPE_INVALID) != FALSE &&
                event_id != nullptr && std::string_view(event_id) == "clicked") {
                if (self->callbacks.on_tray_command) {
                    if (id == 1) {
                        self->callbacks.on_tray_command(kTrayCmdShow);
                    } else if (id == 2) {
                        self->callbacks.on_tray_command(kTrayCmdToggleDiscoverable);
                    } else if (id == 4) {
                        self->callbacks.on_tray_command(kTrayCmdExit);
                    }
                }
            }
            DBusMsgPtr reply(dbus_message_new_method_return(msg));
            dbus_connection_send(c, reply.get(), nullptr);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (dbus_message_is_method_call(msg, "com.canonical.dbusmenu", "AboutToShow")) {
            DBusMsgPtr reply(dbus_message_new_method_return(msg));
            const dbus_bool_t need_update = FALSE;
            dbus_message_append_args(reply.get(), DBUS_TYPE_BOOLEAN, &need_update,
                                     DBUS_TYPE_INVALID);
            dbus_connection_send(c, reply.get(), nullptr);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
};

LinuxDbusService::LinuxDbusService() : impl_(std::make_unique<Impl>()) {}
LinuxDbusService::~LinuxDbusService() noexcept { Stop(); }

bool LinuxDbusService::Start(LinuxDbusCallbacks callbacks) {
    Stop();
    dbus_threads_init_default();

    DBusErrorGuard err;
    DBusConnPtr conn(dbus_bus_get_private(DBUS_BUS_SESSION, &err.err));
    if (!conn || dbus_error_is_set(&err.err) != FALSE) {
        return false;
    }
    dbus_connection_set_exit_on_disconnect(conn.get(), FALSE);

    impl_->callbacks = std::move(callbacks);
    impl_->conn = std::move(conn);
    impl_->stop_requested.store(false, std::memory_order_release);

    dbus_bus_add_match(impl_->conn.get(),
                       "type='signal',interface='org.freedesktop.Notifications'", nullptr);
    dbus_bus_add_match(impl_->conn.get(),
                       "type='signal',interface='org.freedesktop.portal.Settings',"
                       "member='SettingChanged'",
                       nullptr);
    dbus_connection_add_filter(impl_->conn.get(), &Impl::SignalFilter, impl_.get(), nullptr);

    static const DBusObjectPathVTable kSniVtable{nullptr, &Impl::SniObjectHandler, nullptr,
                                                 nullptr, nullptr, nullptr};
    static const DBusObjectPathVTable kMenuVtable{nullptr, &Impl::MenuObjectHandler, nullptr,
                                                  nullptr, nullptr, nullptr};
    dbus_connection_register_object_path(impl_->conn.get(), "/StatusNotifierItem", &kSniVtable,
                                         impl_.get());
    dbus_connection_register_object_path(impl_->conn.get(), "/MenuBar", &kMenuVtable,
                                         impl_.get());

    impl_->sni_bus_name = std::format("org.kde.StatusNotifierItem-{}-1", ::getpid());
    dbus_bus_request_name(impl_->conn.get(), impl_->sni_bus_name.c_str(),
                          DBUS_NAME_FLAG_REPLACE_EXISTING, nullptr);

    DBusMsgPtr reg(dbus_message_new_method_call(
        "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
        "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem"));
    if (reg) {
        const char* svc = impl_->sni_bus_name.c_str();
        dbus_message_append_args(reg.get(), DBUS_TYPE_STRING, &svc, DBUS_TYPE_INVALID);
        dbus_connection_send(impl_->conn.get(), reg.get(), nullptr);
    }
    dbus_connection_flush(impl_->conn.get());

    impl_->worker = std::jthread([this](std::stop_token) { impl_->DispatchLoop(); });
    return true;
}

void LinuxDbusService::Stop() noexcept {
    if (!impl_->conn) {
        return;
    }
    SetPreventSleep(false);
    impl_->stop_requested.store(true, std::memory_order_release);
    if (impl_->worker.joinable()) {
        impl_->worker.request_stop();
        impl_->worker.join();
    }
    impl_->conn.reset();
}

void LinuxDbusService::ShowToast(const ToastSpec& spec) noexcept {
    if (!impl_->conn) {
        return;
    }
    DBusMsgPtr msg(dbus_message_new_method_call(
        "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications", "Notify"));
    if (!msg) {
        return;
    }

    dbus_uint32_t replaces_id = 0;
    {
        std::scoped_lock lock(impl_->mu);
        if (!spec.tag.empty()) {
            if (auto it = impl_->tag_to_id.find(spec.tag); it != impl_->tag_to_id.end()) {
                replaces_id = it->second;
            }
        }
    }

    const char* app_name = "Pigeon";
    const char* app_icon = "network-transmit-receive";
    const char* summary = spec.title.c_str();
    const char* body = spec.body.c_str();
    const dbus_int32_t expire_ms = -1;

    DBusMessageIter it{};
    dbus_message_iter_init_append(msg.get(), &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &app_name);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &replaces_id);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &app_icon);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &summary);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &body);

    DBusMessageIter actions{};
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "s", &actions);
    if (!spec.launch_args.empty()) {
        const char* def_k = "default";
        const char* def_l = "Open";
        dbus_message_iter_append_basic(&actions, DBUS_TYPE_STRING, &def_k);
        dbus_message_iter_append_basic(&actions, DBUS_TYPE_STRING, &def_l);
    }
    for (const auto& btn : spec.buttons) {
        const char* k = btn.arguments.c_str();
        const char* l = btn.label.c_str();
        dbus_message_iter_append_basic(&actions, DBUS_TYPE_STRING, &k);
        dbus_message_iter_append_basic(&actions, DBUS_TYPE_STRING, &l);
    }
    dbus_message_iter_close_container(&it, &actions);

    DBusMessageIter hints{};
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &hints);
    AppendVariantString(&hints, "desktop-entry", "pigeon");
    if (spec.silent) {
        AppendVariantBool(&hints, "suppress-sound", TRUE);
    }
    dbus_message_iter_close_container(&it, &hints);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &expire_ms);

    DBusErrorGuard err;
    DBusMsgPtr reply(dbus_connection_send_with_reply_and_block(impl_->conn.get(), msg.get(), 500,
                                                               &err.err));
    if (reply) {
        dbus_uint32_t nid = 0;
        if (dbus_message_get_args(reply.get(), nullptr, DBUS_TYPE_UINT32, &nid,
                                  DBUS_TYPE_INVALID) != FALSE &&
            nid != 0) {
            std::scoped_lock lock(impl_->mu);
            if (!spec.tag.empty()) {
                impl_->tag_to_id[spec.tag] = nid;
                impl_->id_to_tag[nid] = spec.tag;
            }
            if (!spec.launch_args.empty()) {
                impl_->id_to_default_action[nid] = spec.launch_args;
            }
        }
    }
}

void LinuxDbusService::DismissToast(std::string_view tag) noexcept {
    if (!impl_->conn || tag.empty()) {
        return;
    }
    dbus_uint32_t nid = 0;
    {
        std::scoped_lock lock(impl_->mu);
        auto it = impl_->tag_to_id.find(std::string(tag));
        if (it == impl_->tag_to_id.end()) {
            return;
        }
        nid = it->second;
        impl_->tag_to_id.erase(it);
        impl_->id_to_tag.erase(nid);
        impl_->id_to_default_action.erase(nid);
    }
    DBusMsgPtr msg(dbus_message_new_method_call(
        "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications", "CloseNotification"));
    if (msg) {
        dbus_message_append_args(msg.get(), DBUS_TYPE_UINT32, &nid, DBUS_TYPE_INVALID);
        dbus_connection_send(impl_->conn.get(), msg.get(), nullptr);
        dbus_connection_flush(impl_->conn.get());
    }
}

void LinuxDbusService::SetTrayDiscoverableChecked(bool checked) noexcept {
    dbus_uint32_t rev = 1;
    {
        std::scoped_lock lock(impl_->mu);
        if (impl_->tray_discoverable == checked) {
            return;
        }
        impl_->tray_discoverable = checked;
        rev = ++impl_->menu_revision;
    }
    if (!impl_->conn) {
        return;
    }
    DBusMsgPtr sig(dbus_message_new_signal("/MenuBar", "com.canonical.dbusmenu", "LayoutUpdated"));
    if (sig) {
        const dbus_int32_t parent = 0;
        dbus_message_append_args(sig.get(), DBUS_TYPE_UINT32, &rev, DBUS_TYPE_INT32, &parent,
                                 DBUS_TYPE_INVALID);
        dbus_connection_send(impl_->conn.get(), sig.get(), nullptr);
        dbus_connection_flush(impl_->conn.get());
    }
}

void LinuxDbusService::SetPreventSleep(bool active) noexcept {
    if (!impl_->conn) {
        return;
    }
    if (active) {
        if (impl_->inhibit_cookie != 0U) {
            return;
        }
        DBusMsgPtr msg(dbus_message_new_method_call(
            "org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver",
            "org.freedesktop.ScreenSaver", "Inhibit"));
        if (!msg) {
            return;
        }
        const char* app = "Pigeon";
        const char* reason = "File transfer in progress";
        dbus_message_append_args(msg.get(), DBUS_TYPE_STRING, &app, DBUS_TYPE_STRING, &reason,
                                 DBUS_TYPE_INVALID);
        DBusErrorGuard err;
        DBusMsgPtr reply(dbus_connection_send_with_reply_and_block(impl_->conn.get(), msg.get(),
                                                                   300, &err.err));
        if (reply) {
            dbus_uint32_t cookie = 0;
            if (dbus_message_get_args(reply.get(), nullptr, DBUS_TYPE_UINT32, &cookie,
                                      DBUS_TYPE_INVALID) != FALSE) {
                impl_->inhibit_cookie = cookie;
            }
        }
    } else if (impl_->inhibit_cookie != 0U) {
        const dbus_uint32_t cookie = impl_->inhibit_cookie;
        impl_->inhibit_cookie = 0U;
        DBusMsgPtr msg(dbus_message_new_method_call(
            "org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver",
            "org.freedesktop.ScreenSaver", "UnInhibit"));
        if (msg) {
            dbus_message_append_args(msg.get(), DBUS_TYPE_UINT32, &cookie, DBUS_TYPE_INVALID);
            dbus_connection_send(impl_->conn.get(), msg.get(), nullptr);
            dbus_connection_flush(impl_->conn.get());
        }
    }
}

bool LinuxDbusService::QueryPrefersDarkTheme() noexcept {
    DBusErrorGuard err;
    DBusConnPtr conn(dbus_bus_get_private(DBUS_BUS_SESSION, &err.err));
    if (conn && dbus_error_is_set(&err.err) == FALSE) {
        DBusMsgPtr msg(dbus_message_new_method_call(
            "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
            "org.freedesktop.portal.Settings", "Read"));
        if (msg) {
            const char* ns = "org.freedesktop.appearance";
            const char* key = "color-scheme";
            dbus_message_append_args(msg.get(), DBUS_TYPE_STRING, &ns, DBUS_TYPE_STRING, &key,
                                     DBUS_TYPE_INVALID);
            DBusMsgPtr reply(
                dbus_connection_send_with_reply_and_block(conn.get(), msg.get(), 300, &err.err));
            if (reply) {
                DBusMessageIter it{};
                dbus_message_iter_init(reply.get(), &it);
                if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
                    DBusMessageIter v1{};
                    dbus_message_iter_recurse(&it, &v1);
                    if (dbus_message_iter_get_arg_type(&v1) == DBUS_TYPE_VARIANT) {
                        DBusMessageIter v2{};
                        dbus_message_iter_recurse(&v1, &v2);
                        if (dbus_message_iter_get_arg_type(&v2) == DBUS_TYPE_UINT32) {
                            dbus_uint32_t scheme = 0;
                            dbus_message_iter_get_basic(&v2, &scheme);
                            return scheme != 2U; // 1=dark, 2=light, 0=no-preference (default dark)
                        }
                    }
                }
            }
        }
    }
    if (const char* gtk_theme = std::getenv("GTK_THEME"); gtk_theme != nullptr) {
        if (std::string_view(gtk_theme).find("light") != std::string_view::npos ||
            std::string_view(gtk_theme).find("Light") != std::string_view::npos) {
            return false;
        }
    }
    return true;
}

bool LinuxDbusService::RevealInFileManager(const std::filesystem::path& path) noexcept {
    DBusErrorGuard err;
    DBusConnPtr conn(dbus_bus_get_private(DBUS_BUS_SESSION, &err.err));
    if (!conn || dbus_error_is_set(&err.err) != FALSE) {
        return false;
    }
    DBusMsgPtr msg(dbus_message_new_method_call(
        "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1",
        "org.freedesktop.FileManager1", "ShowItems"));
    if (!msg) {
        return false;
    }
    const std::string uri = PercentEncodeFileUri(path);
    const char* uri_c = uri.c_str();
    const char* startup_id = "";
    DBusMessageIter it{};
    DBusMessageIter arr{};
    dbus_message_iter_init_append(msg.get(), &it);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "s", &arr);
    dbus_message_iter_append_basic(&arr, DBUS_TYPE_STRING, &uri_c);
    dbus_message_iter_close_container(&it, &arr);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &startup_id);

    DBusMsgPtr reply(
        dbus_connection_send_with_reply_and_block(conn.get(), msg.get(), 1000, &err.err));
    return reply != nullptr && dbus_error_is_set(&err.err) == FALSE;
}

} // namespace pigeon
