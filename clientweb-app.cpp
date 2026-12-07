#include <gtk/gtk.h>
#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#include <gtk/gtkx.h>
#endif
#include <vte/vte.h>
#include <gio/gunixsocketaddress.h>
#include <gmodule.h>
#include <glib/gstdio.h>
#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_command_line.h"
#include "include/cef_context_menu_handler.h"
#include "include/cef_download_handler.h"
#include "include/cef_display_handler.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_load_handler.h"
#include "include/cef_menu_model.h"
#include "include/cef_render_handler.h"
#include "include/cef_request_context.h"
#include "include/cef_request_handler.h"
#include "include/cef_task.h"
#include "include/cef_unresponsive_process_callback.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdarg>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <limits.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/file.h>
#include "terminal9-native-plugin.h"

#ifndef CLIENTWEB_CEF_ROOT
#define CLIENTWEB_CEF_ROOT ""
#endif

struct WebKitApi {
    void *library = nullptr;
    GtkWidget *(*new_view)() = nullptr;
    void (*load_uri)(GtkWidget *, const gchar *) = nullptr;
    void (*load_request)(GtkWidget *, void *) = nullptr;
    void (*go_back)(GtkWidget *) = nullptr;
    gboolean (*can_go_back)(GtkWidget *) = nullptr;
    void (*go_forward)(GtkWidget *) = nullptr;
    gboolean (*can_go_forward)(GtkWidget *) = nullptr;
    void (*reload)(GtkWidget *) = nullptr;
    void (*terminate_web_process)(GtkWidget *) = nullptr;
    gdouble (*get_zoom_level)(GtkWidget *) = nullptr;
    void (*set_zoom_level)(GtkWidget *, gdouble) = nullptr;
    void (*stop_loading)(GtkWidget *) = nullptr;
    const gchar *(*get_uri)(GtkWidget *) = nullptr;
    const gchar *(*get_title)(GtkWidget *) = nullptr;
    void *(*web_view_get_context)(GtkWidget *) = nullptr;
    void *(*new_ephemeral_context)() = nullptr;
    GtkWidget *(*new_view_with_context)(void *) = nullptr;
    GtkWidget *(*new_view_with_related_view)(GtkWidget *) = nullptr;
    void *(*web_view_get_settings)(GtkWidget *) = nullptr;
    gboolean (*navigation_action_is_user_gesture)(void *) = nullptr;
    void *(*web_view_get_user_content_manager)(GtkWidget *) = nullptr;
    void *(*user_script_new)(const gchar *, gint, gint,
                             const gchar * const *,
                             const gchar * const *) = nullptr;
    void (*user_content_manager_add_script)(void *, void *) = nullptr;
    void (*user_script_unref)(void *) = nullptr;
    GtkWidget *(*download_get_web_view)(void *) = nullptr;
    gdouble (*download_get_estimated_progress)(void *) = nullptr;
    void *(*download_get_response)(void *) = nullptr;
    guint64 (*uri_response_get_content_length)(void *) = nullptr;
    void (*download_set_destination)(void *, const gchar *) = nullptr;
    void (*download_set_allow_overwrite)(void *, gboolean) = nullptr;
    void (*download_cancel)(void *) = nullptr;
    void (*policy_decision_download)(void *) = nullptr;
    void *(*response_policy_decision_get_response)(void *) = nullptr;
    gboolean (*response_policy_decision_is_mime_type_supported)(void *) = nullptr;
    const gchar *(*uri_response_get_mime_type)(void *) = nullptr;
    void *(*navigation_policy_get_action)(void *) = nullptr;
    void (*policy_decision_ignore)(void *) = nullptr;
    void *(*navigation_action_get_request)(void *) = nullptr;
    const gchar *(*uri_request_get_uri)(void *) = nullptr;
    gboolean (*hit_test_context_is_link)(void *) = nullptr;
    const gchar *(*hit_test_get_link_uri)(void *) = nullptr;
    gboolean (*hit_test_context_is_image)(void *) = nullptr;
    const gchar *(*hit_test_get_image_uri)(void *) = nullptr;
    void *(*context_menu_item_new_from_gaction)(GAction *, const gchar *,
                                                 GVariant *) = nullptr;
    void (*context_menu_append)(void *, void *) = nullptr;
    GList *(*context_menu_get_items)(void *) = nullptr;
    gint (*context_menu_item_get_stock_action)(void *) = nullptr;
    void (*context_menu_remove)(void *, void *) = nullptr;
};

struct ClientWebWindow;
struct DownloadInfo;
struct BrowserSubtab;
static void release_private_context(ClientWebWindow *owner);
static bool native_plugin_mode = false;

struct TerminalCell {
    long col = 0;
    long row = 0;
};

static bool operator<(TerminalCell left, TerminalCell right)
{
    return left.row < right.row ||
           (left.row == right.row && left.col < right.col);
}

struct TerminalSelection {
    TerminalCell anchor;
    TerminalCell end;
    long preferred_col = 0;
    bool extending = false;

    bool has_range() const
    {
        return extending && (anchor < end || end < anchor);
    }
};

struct ClientWeb {
    ClientWebWindow *owner = nullptr;
    GtkWidget *window = nullptr;
    GtkWidget *page = nullptr;
    GtkWidget *split = nullptr;
    GtkWidget *terminal = nullptr;
    GtkWidget *browser_page = nullptr;
    GtkWidget *browser_notebook = nullptr;
    GtkWidget *web_view = nullptr;
    GtkWidget *download_status = nullptr;
    GtkWidget *page_address_status = nullptr;
    GtkWidget *address = nullptr;
    WebKitApi *webkit = nullptr;
    GSocketService *service = nullptr;
    gchar *socket_path = nullptr;
    gchar *bash_rc_path = nullptr;
    GtkWidget *tab_title = nullptr;
    GtkWidget *tab_header = nullptr;
    GtkWidget *tab_close_button = nullptr;
    GSimpleAction *open_link_action = nullptr;
    GSimpleAction *open_link_window_action = nullptr;
    GSimpleAction *open_image_window_action = nullptr;
    GSimpleAction *open_private_link_action = nullptr;
    GSimpleAction *open_link_here_action = nullptr;
    GSimpleAction *copy_link_action = nullptr;
    std::string context_link_uri;
    std::string context_image_uri;
    std::string program_dir;
    std::string requested_uri;
    guint tab_id = 0;
    guint focus_source_id = 0;
    guint split_source_id = 0;
    guint split_resize_attempts = 0;
    gdouble debug_pointer_x = 0;
    gdouble debug_pointer_y = 0;
    guint debug_input_sequence = 0;
    guint debug_scroll_events_since_log = 0;
    TerminalSelection selection;
    bool address_visible = false;
    bool private_mode = false;
    bool private_mode_persistent = false;
    bool private_palette_active = false;
    bool terminal_palette_initialized = false;
    bool private_window = false;
    bool closing = false;
    bool navigation_failed = false;
    bool web_process_unresponsive = false;
    bool debug_have_pointer_position = false;
    gint64 debug_last_pointer_log_us = 0;
    gint64 debug_last_scroll_log_us = 0;
    bool debug_have_hover_target = false;
    bool debug_hover_is_link = false;
    std::vector<DownloadInfo *> downloads;
    std::vector<BrowserSubtab *> browser_tabs;
};

struct ClientWebWindow {
    ~ClientWebWindow()
    {
        if (accelerators)
            g_object_unref(accelerators);
        release_private_context(this);
    }

    GtkWidget *window = nullptr;
    GtkWidget *root = nullptr;
    GtkWidget *notebook = nullptr;
    GtkWidget *header_bar = nullptr;
    GtkWidget *content_overlay = nullptr;
    GtkWidget *fullscreen_controls = nullptr;
    GtkWidget *minimize_button = nullptr;
    GtkWidget *maximize_button = nullptr;
    GtkWidget *fullscreen_button = nullptr;
    GtkWidget *shortcuts_dialog = nullptr;
    GtkAccelGroup *accelerators = nullptr;
    WebKitApi *webkit = nullptr;
    void *private_context = nullptr;
    const Terminal9NativeHostV1 *native_host = nullptr;
    ClientWebWindow *parent = nullptr;
    std::string program_dir;
    guint window_id = 0;
    std::vector<ClientWeb *> tabs;
    guint next_tab_id = 1;
    gint fullscreen_restore_width = 0;
    gint fullscreen_restore_height = 0;
    bool fullscreen_restore_maximized = false;
    bool fullscreen_restore_valid = false;
    bool closing = false;
    bool delete_when_closed = false;
    bool private_window = false;
    bool embedded = false;
};

struct DownloadInfo {
    ClientWeb *app = nullptr;
    WebKitApi *webkit = nullptr;
    std::string filename;
    std::string destination_path;
    guint64 expected_size = 0;
    guint debug_progress_bucket = G_MAXUINT;
};

struct BrowserSubtab {
    ClientWeb *owner = nullptr;
    GtkWidget *page = nullptr;
    GtkWidget *web_view = nullptr;
    GtkWidget *tab_header = nullptr;
    GtkWidget *tab_title = nullptr;
    GtkWidget *close_button = nullptr;
    std::string requested_uri;
    bool private_mode = false;
    bool navigation_failed = false;
    bool reload_after_process_termination = false;
    guint unresponsive_recovery_source_id = 0;
    bool automatic_recovery_used = false;
    bool automatic_recovery_reload_pending = false;
};

class ClientWebCefView final : public CefClient,
                               public CefLifeSpanHandler,
                               public CefLoadHandler,
                               public CefDisplayHandler,
                               public CefRenderHandler,
                               public CefContextMenuHandler,
                               public CefRequestHandler,
                               public CefDownloadHandler {
public:
    explicit ClientWebCefView(GtkWidget *widget,
                              CefRefPtr<CefRequestContext> context);
    ~ClientWebCefView() override;

    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
    CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
    CefRefPtr<CefRenderHandler> GetRenderHandler() override { return this; }
    CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override
    {
        return this;
    }
    CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
    CefRefPtr<CefDownloadHandler> GetDownloadHandler() override
    {
        return this;
    }

    void SetOwner(ClientWeb *owner) { owner_ = owner; }
    void CreateBrowser();
    void LoadUri(const std::string &uri);
    void GoBack();
    void GoForward();
    bool CanGoBack() const;
    bool CanGoForward() const;
    void Reload();
    void Stop();
    gdouble GetZoomLevel() const;
    void SetZoomLevel(gdouble level);
    const gchar *GetUri() const { return uri_.c_str(); }
    const gchar *GetTitle() const { return title_.c_str(); }
    void SendMouseMove(GdkEventMotion *event);
    void SendMouseButton(GdkEventButton *event, bool pressed);
    GdkEvent *TakeContextMenuTriggerEvent();
    void SendScroll(GdkEventScroll *event);
    void SendFocus(bool focused);
    void SendKey(GdkEventKey *event, bool pressed);
    void Resize(int width, int height);
    gboolean Draw(cairo_t *cr);
    void TerminateRenderer();
    bool RendererUnresponsive() const
    {
        return renderer_unresponsive_.load();
    }

    CefRefPtr<CefRequestContext> context;
    GtkWidget *widget = nullptr;
    ClientWeb *owner_ = nullptr;
    CefRefPtr<CefBrowser> browser;
    std::string uri_;
    std::string title_;
    std::string pending_uri_;
    CefRefPtr<CefUnresponsiveProcessCallback> hang_callback_;
    gint64 debug_last_wheel_log_us_ = 0;
    // GTK's popup takes focus temporarily; this must not cancel CEF's
    // outstanding context-menu callback. Accessed only on the GTK thread.
    bool context_menu_visible = false;

    bool OnBeforePopup(CefRefPtr<CefBrowser> browser,
                       CefRefPtr<CefFrame> frame, int popup_id,
                       const CefString &target_url,
                       const CefString &target_frame_name,
                       CefLifeSpanHandler::WindowOpenDisposition target_disposition,
                       bool user_gesture,
                       const CefPopupFeatures &popup_features,
                       CefWindowInfo &window_info,
                       CefRefPtr<CefClient> &client,
                       CefBrowserSettings &settings,
                       CefRefPtr<CefDictionaryValue> &extra_info,
                       bool *no_javascript_access) override;
    void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
    void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;
    void OnLoadStart(CefRefPtr<CefBrowser> browser,
                     CefRefPtr<CefFrame> frame,
                     TransitionType transition_type) override;
    void OnLoadEnd(CefRefPtr<CefBrowser> browser,
                   CefRefPtr<CefFrame> frame,
                   int http_status_code) override;
    void OnLoadError(CefRefPtr<CefBrowser> browser,
                     CefRefPtr<CefFrame> frame,
                     ErrorCode error_code,
                     const CefString &error_text,
                     const CefString &failed_url) override;
    void OnAddressChange(CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefFrame> frame,
                         const CefString &url) override;
    void OnTitleChange(CefRefPtr<CefBrowser> browser,
                       const CefString &title) override;
    bool OnCursorChange(CefRefPtr<CefBrowser> browser,
                        CefCursorHandle cursor,
                        cef_cursor_type_t type,
                        const CefCursorInfo &custom_cursor_info) override;
    void GetViewRect(CefRefPtr<CefBrowser> browser,
                     CefRect &rect) override;
    void OnPaint(CefRefPtr<CefBrowser> browser,
                 PaintElementType type,
                 const RectList &dirty_rects,
                 const void *buffer,
                 int width,
                 int height) override;
    void OnBeforeContextMenu(CefRefPtr<CefBrowser> browser,
                             CefRefPtr<CefFrame> frame,
                             CefRefPtr<CefContextMenuParams> params,
                             CefRefPtr<CefMenuModel> model) override;
    bool RunContextMenu(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame,
                        CefRefPtr<CefContextMenuParams> params,
                        CefRefPtr<CefMenuModel> model,
                        CefRefPtr<CefRunContextMenuCallback> callback) override;
    bool OnContextMenuCommand(CefRefPtr<CefBrowser> browser,
                              CefRefPtr<CefFrame> frame,
                              CefRefPtr<CefContextMenuParams> params,
                              int command_id,
                              EventFlags event_flags) override;
    bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame,
                        CefRefPtr<CefRequest> request,
                        bool user_gesture,
                        bool is_redirect) override;
    bool OnOpenURLFromTab(
        CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
        const CefString &target_url,
        CefRequestHandler::WindowOpenDisposition target_disposition,
        bool user_gesture) override;
    void OnRenderProcessTerminated(CefRefPtr<CefBrowser> browser,
                                   TerminationStatus status,
                                   int error_code,
                                   const CefString &error_string) override;
    bool OnRenderProcessUnresponsive(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefUnresponsiveProcessCallback> callback) override;
    void OnRenderProcessResponsive(CefRefPtr<CefBrowser> browser) override;
    bool OnBeforeDownload(CefRefPtr<CefBrowser> browser,
                          CefRefPtr<CefDownloadItem> download_item,
                          const CefString &suggested_name,
                          CefRefPtr<CefBeforeDownloadCallback> callback) override;
    void OnDownloadUpdated(CefRefPtr<CefBrowser> browser,
                           CefRefPtr<CefDownloadItem> download_item,
                           CefRefPtr<CefDownloadItemCallback> callback) override;

private:
    std::atomic<int> width_{1};
    std::atomic<int> height_{1};
    std::atomic<bool> renderer_unresponsive_{false};
    std::atomic<bool> first_paint_logged_{false};
    std::atomic<bool> first_draw_logged_{false};
    std::mutex frame_mutex_;
    std::mutex context_menu_event_mutex_;
    GdkEvent *context_menu_trigger_event_ = nullptr;
    std::vector<unsigned char> frame_;
    int frame_width_ = 0;
    int frame_height_ = 0;
    IMPLEMENT_REFCOUNTING(ClientWebCefView);
};

class ClientWebCefApp final : public CefApp,
                              public CefBrowserProcessHandler {
public:
    CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override
    {
        return this;
    }

    void OnBeforeCommandLineProcessing(
        const CefString &, CefRefPtr<CefCommandLine> command_line) override
    {
        const std::string resources =
            std::string(CLIENTWEB_CEF_ROOT) + "/Release";
        command_line->AppendSwitchWithValue("resources-dir-path", resources);
        command_line->AppendSwitchWithValue("locales-dir-path",
                                            resources + "/locales");
        if (!g_getenv("CLIENTWEB_ENABLE_GPU"))
            command_line->AppendSwitch("disable-gpu");
    }

private:
    IMPLEMENT_REFCOUNTING(ClientWebCefApp);
};

static CefRefPtr<ClientWebCefApp> cef_app;
static CefMainArgs cef_main_args;
static bool cef_runtime_initialized = false;
static int cef_profile_lock_fd = -1;

static void on_load_changed(GtkWidget *view, gint event, gpointer data);
static void apply_website_zoom(WebKitApi *webkit, GtkWidget *view,
                               const gchar *uri);
static gboolean on_load_failed(GtkWidget *, gint, const gchar *, GError *,
                               gpointer);
static void on_web_process_terminated(GtkWidget *, gint, gpointer);
static void on_web_process_responsiveness_changed(GObject *, GParamSpec *,
                                                 gpointer);
static void reload_web_view(ClientWeb *, GtkWidget *,
                            const gchar *trigger = "unspecified");
static gboolean auto_recover_unresponsive_web_view(gpointer);
static void set_download_status(ClientWeb *app, const std::string &message);
static void update_page_address_status(ClientWeb *app, const gchar *uri);
static gboolean on_web_button_press(GtkWidget *, GdkEventButton *, gpointer);
static gboolean on_web_button_release(GtkWidget *, GdkEventButton *, gpointer);
static gboolean on_web_motion(GtkWidget *, GdkEventMotion *, gpointer);
static gboolean on_web_enter(GtkWidget *, GdkEventCrossing *, gpointer);
static gboolean on_web_leave(GtkWidget *, GdkEventCrossing *, gpointer);
static gboolean on_web_scroll(GtkWidget *, GdkEventScroll *, gpointer);
static gboolean on_web_focus_change(GtkWidget *, GdkEventFocus *, gpointer);
static void on_web_mouse_target_changed(GtkWidget *, gpointer, guint, gpointer);
static void on_web_size_allocate(GtkWidget *, GtkAllocation *, gpointer);
static gboolean on_web_draw(GtkWidget *, cairo_t *, gpointer);
static void on_title_changed(GObject *object, GParamSpec *spec, gpointer data);
static gboolean on_web_decide_policy(GtkWidget *, gpointer, gint, gpointer);
static GtkWidget *on_web_view_create(GtkWidget *, gpointer, gpointer);
static gboolean on_web_context_menu(GtkWidget *, gpointer, GdkEvent *,
                                    gpointer, gpointer);
static void on_web_context_download_started(GObject *, GObject *, gpointer);
static gboolean on_download_decide_destination(GObject *, const gchar *,
                                                gpointer);
static void on_download_progress_changed(GObject *, GParamSpec *, gpointer);
static void on_download_finished(GObject *, gpointer);
static void on_download_failed(GObject *, GError *, gpointer);
static void connect_download_context(ClientWeb *app);
static void install_video_arrow_seek_script(WebKitApi *webkit,
                                            GtkWidget *view);
static void on_open_link_in_new_tab(GSimpleAction *, GVariant *, gpointer);
static void on_open_link_in_new_window(GSimpleAction *, GVariant *, gpointer);
static void on_open_image_in_new_window(GSimpleAction *, GVariant *, gpointer);
static void on_open_link_in_private_window(GSimpleAction *, GVariant *, gpointer);
static void on_open_link_here(GSimpleAction *, GVariant *, gpointer);
static void on_copy_link(GSimpleAction *, GVariant *, gpointer);
static void on_browser_switch_page(GtkNotebook *, GtkWidget *, guint, gpointer);
static void on_close_browser_tab(GtkButton *, gpointer);
static void on_notebook_switch_page(GtkNotebook *, GtkWidget *, guint,
                                    gpointer);
static void set_terminal_private_palette(ClientWeb *app, bool private_mode);
static void on_show_keyboard_shortcuts(GtkMenuItem *, gpointer data);
static GtkWidget *initialize_window_ui(ClientWebWindow *owner,
                                       const gchar *title,
                                       GtkWidget *host_window = nullptr);
static void on_window_menu_action(GtkMenuItem *, gpointer data);
static gboolean on_web_view_key_press(GtkWidget *, GdkEventKey *, gpointer);
static gboolean on_web_view_key_release(GtkWidget *, GdkEventKey *, gpointer);
static bool handle_window_shortcut(ClientWeb *app, guint keyval, guint state);
static ClientWeb *current_client_tab(ClientWebWindow *owner);
static void on_close_tab_clicked(GtkButton *, gpointer);
static void on_terminal_child_exited(VteTerminal *, gint, gpointer);
static GtkWidget *make_terminal_context_menu(ClientWeb *app);
static void close_tab(ClientWeb *app);
static void cleanup_tab(ClientWeb *app);
static ClientWeb *create_tab(ClientWebWindow *owner, const gchar *uri = nullptr,
                             bool private_mode = false);
static BrowserSubtab *create_browser_subtab(ClientWeb *app,
                                              const gchar *uri,
                                              bool private_mode,
                                              GObject *web_request = nullptr,
                                              GtkWidget *related_view = nullptr);
static ClientWebWindow *create_private_window(ClientWeb *source,
                                               const std::string &uri);
static ClientWebWindow *create_child_window(ClientWeb *source,
                                             bool private_mode,
                                             const gchar *uri = nullptr);

static guint live_window_count = 0;
static guint next_window_id = 1;
static std::vector<ClientWebWindow *> closed_window_owners;
static std::vector<ClientWebWindow *> live_window_owners;
static void *shared_private_context = nullptr;
static guint private_context_owner_count = 0;
static std::map<std::string, gdouble> website_zoom_levels;

static void *private_context_for(ClientWebWindow *owner)
{
    if (!owner)
        return nullptr;
    if (owner->private_context)
        return owner->private_context;

    if (!shared_private_context && owner->webkit)
        shared_private_context = owner->webkit->new_ephemeral_context();
    if (shared_private_context) {
        owner->private_context = g_object_ref(shared_private_context);
        ++private_context_owner_count;
    }
    return owner->private_context;
}

static void release_private_context(ClientWebWindow *owner)
{
    if (!owner || !owner->private_context)
        return;
    g_object_unref(owner->private_context);
    owner->private_context = nullptr;
    if (private_context_owner_count > 0)
        --private_context_owner_count;
    if (private_context_owner_count == 0 && shared_private_context) {
        g_object_unref(shared_private_context);
        shared_private_context = nullptr;
    }
}

static bool owner_has_private_views(ClientWebWindow *owner)
{
    if (!owner)
        return false;
    for (ClientWeb *tab : owner->tabs) {
        if (tab->private_window || tab->private_mode ||
            tab->private_mode_persistent)
            return true;
        for (BrowserSubtab *subtab : tab->browser_tabs)
            if (subtab->private_mode)
                return true;
    }
    return false;
}
#ifdef GDK_WINDOWING_X11
static Window clientweb_embed_socket_id = 0;
#endif

enum class WindowMenuAction {
    NewTerminalTab,
    NewBrowserTab,
    NewWindow,
    CloseWindow,
    CloseOtherWindows,
    CloseChildWindows,
    CloseAllWindows,
    Copy,
    Paste,
    SelectAll,
    ClearSelection,
    HideBrowser,
    RestoreBrowser,
    Reload,
    ZoomIn,
    ZoomOut,
    ResetZoom,
    KeyboardShortcuts
};

struct WindowMenuEntry {
    const gchar *label;
    WindowMenuAction action;
    bool separator = false;
};
static void set_window_title(ClientWebWindow *owner, const gchar *title)
{
    if (!owner || !title)
        return;
    const gchar *display_title = owner->embedded
        ? "terminal9-CLIentWeb 2.0" : title;
    gtk_window_set_title(GTK_WINDOW(owner->window), display_title);
    if (owner->header_bar)
        gtk_header_bar_set_title(GTK_HEADER_BAR(owner->header_bar),
                                 display_title);
}

static void toggle_window_fullscreen(ClientWebWindow *owner)
{
    if (!owner || !owner->window)
        return;
    GdkWindow *gdk_window = gtk_widget_get_window(owner->window);
    const GdkWindowState state = gdk_window ?
        gdk_window_get_state(gdk_window) :
        static_cast<GdkWindowState>(0);
    if (state & GDK_WINDOW_STATE_FULLSCREEN) {
        gtk_window_unfullscreen(GTK_WINDOW(owner->window));
        if (owner->fullscreen_restore_valid) {
            if (owner->fullscreen_restore_maximized) {
                gtk_window_maximize(GTK_WINDOW(owner->window));
            } else {
                gtk_window_unmaximize(GTK_WINDOW(owner->window));
                if (owner->fullscreen_restore_width > 0 &&
                    owner->fullscreen_restore_height > 0)
                    gtk_window_resize(GTK_WINDOW(owner->window),
                                      owner->fullscreen_restore_width,
                                      owner->fullscreen_restore_height);
            }
        }
        owner->fullscreen_restore_valid = false;
        return;
    }

    gint width = 0;
    gint height = 0;
    gtk_window_get_size(GTK_WINDOW(owner->window), &width, &height);
    owner->fullscreen_restore_width = width;
    owner->fullscreen_restore_height = height;
    owner->fullscreen_restore_maximized =
        (state & GDK_WINDOW_STATE_MAXIMIZED) != 0;
    owner->fullscreen_restore_valid = true;
    gtk_window_fullscreen(GTK_WINDOW(owner->window));
}

static void on_minimize_clicked(GtkButton *, gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    if (owner && owner->window)
        gtk_window_iconify(GTK_WINDOW(owner->window));
}

static void on_maximize_clicked(GtkButton *, gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    if (!owner || !owner->window)
        return;
    GdkWindow *gdk_window = gtk_widget_get_window(owner->window);
    const GdkWindowState state = gdk_window ?
        gdk_window_get_state(gdk_window) :
        static_cast<GdkWindowState>(0);
    if (state & GDK_WINDOW_STATE_FULLSCREEN) {
        gtk_window_unfullscreen(GTK_WINDOW(owner->window));
        owner->fullscreen_restore_valid = false;
        gtk_window_maximize(GTK_WINDOW(owner->window));
    } else if (state & GDK_WINDOW_STATE_MAXIMIZED) {
        gtk_window_unmaximize(GTK_WINDOW(owner->window));
    } else {
        gtk_window_maximize(GTK_WINDOW(owner->window));
    }
}

static void on_fullscreen_clicked(GtkButton *, gpointer data)
{
    toggle_window_fullscreen(static_cast<ClientWebWindow *>(data));
}

static GtkWidget *make_window_control(ClientWebWindow *owner,
                                      const gchar *icon,
                                      const gchar *tooltip,
                                      GCallback callback)
{
    GtkWidget *button = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_MENU);
    gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
    gtk_widget_set_focus_on_click(button, FALSE);
    gtk_widget_set_tooltip_text(button, tooltip);
    g_signal_connect(button, "clicked", callback, owner);
    return button;
}

static void add_titlebar_controls(ClientWebWindow *owner)
{
    if (!owner || !owner->header_bar ||
        !GTK_IS_HEADER_BAR(owner->header_bar))
        return;
    owner->fullscreen_button = make_window_control(
        owner, "view-fullscreen-symbolic", "Toggle fullscreen",
        G_CALLBACK(on_fullscreen_clicked));
    owner->maximize_button = make_window_control(
        owner, "window-maximize-symbolic", "Maximize or restore",
        G_CALLBACK(on_maximize_clicked));
    owner->minimize_button = make_window_control(
        owner, "window-minimize-symbolic", "Minimize",
        G_CALLBACK(on_minimize_clicked));
    gtk_header_bar_pack_end(GTK_HEADER_BAR(owner->header_bar),
                            owner->fullscreen_button);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(owner->header_bar),
                            owner->maximize_button);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(owner->header_bar),
                            owner->minimize_button);
}

static void on_window_state_changed(GtkWidget *, GdkEventWindowState *event,
                                    gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    if (!owner || !owner->fullscreen_controls)
        return;
    if (event->new_window_state & GDK_WINDOW_STATE_FULLSCREEN) {
        gtk_widget_set_no_show_all(owner->fullscreen_controls, FALSE);
        gtk_widget_show_all(owner->fullscreen_controls);
        gtk_widget_set_no_show_all(owner->fullscreen_controls, TRUE);
    } else {
        gtk_widget_hide(owner->fullscreen_controls);
    }
}

static void add_fullscreen_controls(ClientWebWindow *owner)
{
    if (!owner || !owner->content_overlay)
        return;
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_set_halign(controls, GTK_ALIGN_END);
    gtk_widget_set_valign(controls, GTK_ALIGN_START);
    gtk_widget_set_margin_top(controls, 8);
    gtk_widget_set_margin_end(controls, 8);
    gtk_box_pack_start(GTK_BOX(controls),
        make_window_control(owner, "window-minimize-symbolic", "Minimize",
                            G_CALLBACK(on_minimize_clicked)),
        FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(controls),
        make_window_control(owner, "window-maximize-symbolic",
                            "Maximize or restore",
                            G_CALLBACK(on_maximize_clicked)),
        FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(controls),
        make_window_control(owner, "view-fullscreen-symbolic",
                            "Exit or enter fullscreen",
                            G_CALLBACK(on_fullscreen_clicked)),
        FALSE, FALSE, 0);
    owner->fullscreen_controls = controls;
    gtk_overlay_add_overlay(GTK_OVERLAY(owner->content_overlay), controls);
    gtk_widget_set_no_show_all(controls, TRUE);
    gtk_widget_hide(controls);
}

static void destroy_owner_window(ClientWebWindow *owner)
{
    if (!owner)
        return;
    if (owner->embedded && owner->native_host &&
        owner->native_host->close_window && !owner->closing) {
        owner->closing = true;
        owner->native_host->close_window(owner->window);
        return;
    }
    const bool embedded = owner->embedded;
    GtkWidget *window = owner->window;
    GtkWidget *target = embedded ? owner->root : window;
    if (target && GTK_IS_WIDGET(target) && !gtk_widget_in_destruction(target))
        gtk_widget_destroy(target);
    if (embedded && window && GTK_IS_WIDGET(window) &&
        !gtk_widget_in_destruction(window))
        gtk_widget_destroy(window);
}

static BrowserSubtab *find_browser_subtab(ClientWeb *app, GtkWidget *view);

template <typename Function>
static bool load_symbol(void *library, const char *name, Function *function)
{
    *function = reinterpret_cast<Function>(dlsym(library, name));
    return *function != nullptr;
}

static bool debug_enabled()
{
    const gchar *value = g_getenv("CLIENTWEB_DEBUG");
    if (value && *value)
        return g_strcmp0(value, "0") != 0;
    return native_plugin_mode;
}

static std::string diagnostic_origin(const gchar *uri, bool private_mode)
{
    if (private_mode)
        return "(private)";
    if (!uri || !*uri)
        return "(no-uri)";

    GError *error = nullptr;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error);
    if (!parsed) {
        g_clear_error(&error);
        return "(invalid-uri)";
    }
    const gchar *scheme = g_uri_get_scheme(parsed);
    const gchar *host = g_uri_get_host(parsed);
    std::string origin;
    if (scheme)
        origin = scheme;
    if (host && *host) {
        origin += "://";
        origin += host;
        const gint port = g_uri_get_port(parsed);
        if (port >= 0)
            origin += ":" + std::to_string(port);
    } else if (scheme) {
        origin += ":";
    }
    g_uri_unref(parsed);
    return origin.empty() ? "(opaque-uri)" : origin;
}

static const gchar *webkit_termination_reason_name(gint reason)
{
    switch (reason) {
    case 0: return "crashed";
    case 1: return "exceeded-memory-limit";
    case 2: return "terminated-by-api";
    default: return "unknown";
    }
}

static int debug_log_fd = -1;
static bool debug_fallback_stderr = false;
static GMutex diagnostic_mutex;

static void write_diagnostic(bool debug_event, const gchar *format, va_list args)
{
    if (debug_event && !debug_enabled())
        return;

    gchar *message = g_strdup_vprintf(format, args);
    const gint64 wall_time_us = g_get_real_time();
    GDateTime *date_time = g_date_time_new_from_unix_utc(
        wall_time_us / G_USEC_PER_SEC);
    gchar *timestamp = date_time ?
        g_date_time_format(date_time, "%Y-%m-%dT%H:%M:%S") :
        g_strdup("unknown-time");
    const gchar *level = debug_event ? "DEBUG" : "ERROR";
    gchar *record = g_strdup_printf(
        "%s.%06" G_GINT64_FORMAT "Z mono=%" G_GINT64_FORMAT
        " pid=%ld %-5s %s\n",
        timestamp ? timestamp : "unknown-time",
        wall_time_us % G_USEC_PER_SEC, g_get_monotonic_time(),
        static_cast<long>(getpid()), level, message ? message : "");
    g_free(message);
    g_free(timestamp);
    if (date_time)
        g_date_time_unref(date_time);

    g_mutex_lock(&diagnostic_mutex);
    if (debug_log_fd >= 0) {
        size_t offset = 0;
        const size_t length = record ? strlen(record) : 0;
        while (offset < length) {
            const ssize_t count = write(debug_log_fd, record + offset,
                                        length - offset);
            if (count < 0 && errno == EINTR)
                continue;
            if (count <= 0) {
                const int saved_errno = count < 0 ? errno : EIO;
                close(debug_log_fd);
                debug_log_fd = -1;
                debug_fallback_stderr = true;
                g_printerr("ClientWeb: diagnostic log write failed: %s\n",
                           g_strerror(saved_errno));
                break;
            }
            offset += static_cast<size_t>(count);
        }
    }
    if (debug_log_fd < 0 && (!debug_event || debug_fallback_stderr))
        g_printerr("%s", record ? record : "ClientWeb: diagnostic formatting failed\n");
    g_mutex_unlock(&diagnostic_mutex);
    g_free(record);
}

static void debug_log(const gchar *format, ...)
{
    va_list args;
    va_start(args, format);
    write_diagnostic(true, format, args);
    va_end(args);
}

static void error_log(const gchar *format, ...)
{
    va_list args;
    va_start(args, format);
    write_diagnostic(false, format, args);
    va_end(args);
}

static void initialize_debug_log()
{
    if (!debug_enabled() || debug_log_fd >= 0)
        return;

    const gchar *configured_path = g_getenv("CLIENTWEB_DEBUG_LOG");
    gchar *directory = nullptr;
    gchar *path = nullptr;
    if (configured_path && *configured_path) {
        path = g_strdup(configured_path);
        directory = g_path_get_dirname(path);
    } else {
        directory = g_build_filename(g_get_user_state_dir(), "clientweb", nullptr);
        path = g_strdup_printf("%s/debug-%ld.log", directory,
                               static_cast<long>(getpid()));
    }
    if (g_mkdir_with_parents(directory, 0700) != 0) {
        const int saved_errno = errno;
        debug_fallback_stderr = true;
        g_printerr("ClientWeb: could not create diagnostic directory '%s': %s\n",
                   directory, g_strerror(saved_errno));
        g_free(path);
        g_free(directory);
        return;
    }
    int flags = O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    debug_log_fd = open(path, flags, 0600);
    if (debug_log_fd >= 0) {
        struct stat info = {};
        if (fstat(debug_log_fd, &info) != 0 || !S_ISREG(info.st_mode) ||
            info.st_uid != geteuid() || fchmod(debug_log_fd, 0600) != 0) {
            const int saved_errno = errno ? errno : EACCES;
            close(debug_log_fd);
            debug_log_fd = -1;
            debug_fallback_stderr = true;
            g_printerr("ClientWeb: refusing unsafe diagnostic log '%s': %s\n",
                       path, g_strerror(saved_errno));
        }
    }
    if (debug_log_fd >= 0) {
        debug_log("ClientWeb debug log started at %s", path);
    } else {
        const int saved_errno = errno;
        debug_fallback_stderr = true;
        g_printerr("ClientWeb: could not open diagnostic log '%s': %s\n",
                   path, g_strerror(saved_errno));
    }
    g_free(path);
    g_free(directory);
}

static bool initialize_cef_runtime(const std::string &program_dir);
static GtkWidget *cef_new_view();
static void cef_load_uri(GtkWidget *, const gchar *);
static void cef_go_back(GtkWidget *);
static gboolean cef_can_go_back(GtkWidget *);
static void cef_go_forward(GtkWidget *);
static gboolean cef_can_go_forward(GtkWidget *);
static void cef_reload(GtkWidget *);
static void cef_terminate_web_process(GtkWidget *);
static gdouble cef_get_zoom_level(GtkWidget *);
static void cef_set_zoom_level(GtkWidget *, gdouble);
static void cef_stop_loading(GtkWidget *);
static const gchar *cef_get_uri(GtkWidget *);
static const gchar *cef_get_title(GtkWidget *);
static void *cef_new_ephemeral_context();
static GtkWidget *cef_new_view_with_context(void *);
static GtkWidget *cef_new_view_with_related_view(GtkWidget *);

static bool load_webkit_api(WebKitApi *api, const std::string &program_dir)
{
    if (!api || !initialize_cef_runtime(program_dir))
        return false;
    api->new_view = cef_new_view;
    api->load_uri = cef_load_uri;
    api->go_back = cef_go_back;
    api->can_go_back = cef_can_go_back;
    api->go_forward = cef_go_forward;
    api->can_go_forward = cef_can_go_forward;
    api->reload = cef_reload;
    api->terminate_web_process = cef_terminate_web_process;
    api->get_zoom_level = cef_get_zoom_level;
    api->set_zoom_level = cef_set_zoom_level;
    api->stop_loading = cef_stop_loading;
    api->get_uri = cef_get_uri;
    api->get_title = cef_get_title;
    api->new_ephemeral_context = cef_new_ephemeral_context;
    api->new_view_with_context = cef_new_view_with_context;
    api->new_view_with_related_view = cef_new_view_with_related_view;
    return true;
}

static bool initialize_cef_runtime(const std::string &program_dir)
{
    if (cef_runtime_initialized)
        return true;

    const gchar *helper_override = g_getenv("CLIENTWEB_CEF_HELPER");
    gchar *helper_path = helper_override && *helper_override
        ? g_strdup(helper_override)
        : g_build_filename(program_dir.c_str(), "cef-browser-helper.bin",
                           nullptr);
    const std::string resources =
        std::string(CLIENTWEB_CEF_ROOT) + "/Release";
    const std::string locales = resources + "/locales";
    if (!g_file_test(helper_path, G_FILE_TEST_IS_EXECUTABLE) ||
        !g_file_test((resources + "/icudtl.dat").c_str(), G_FILE_TEST_EXISTS) ||
        !g_file_test((resources + "/libcef.so").c_str(), G_FILE_TEST_EXISTS)) {
        error_log("ClientWeb: CEF runtime files are unavailable (helper=%s, resources=%s).",
                  helper_path, resources.c_str());
        g_free(helper_path);
        return false;
    }

    const std::string user_data =
        std::string(g_get_user_data_dir()) + "/clientweb/chromium";
    if (g_mkdir_with_parents(user_data.c_str(), 0700) != 0) {
        error_log("ClientWeb: cannot create Chromium profile directory: %s",
                  g_strerror(errno));
        g_free(helper_path);
        return false;
    }

    std::string cache_root = user_data;
    const std::string lock_path = user_data + "/profile.lock";
    const int lock_fd = open(lock_path.c_str(),
                             O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock_fd >= 0 && flock(lock_fd, LOCK_EX | LOCK_NB) == 0) {
        cef_profile_lock_fd = lock_fd;
    } else {
        if (lock_fd >= 0)
            close(lock_fd);
        cache_root += "/sessions/" + std::to_string(getpid());
        debug_log("ClientWeb: using a separate Chromium profile for this concurrent window.");
    }
    if (g_mkdir_with_parents(cache_root.c_str(), 0700) != 0) {
        error_log("ClientWeb: cannot create Chromium profile directory: %s",
                  g_strerror(errno));
        if (cef_profile_lock_fd >= 0) {
            close(cef_profile_lock_fd);
            cef_profile_lock_fd = -1;
        }
        g_free(helper_path);
        return false;
    }

    CefSettings settings;
    settings.multi_threaded_message_loop = true;
    settings.windowless_rendering_enabled = true;
    settings.log_severity = LOGSEVERITY_WARNING;
    CefString(&settings.browser_subprocess_path) = helper_path;
    CefString(&settings.resources_dir_path) = resources;
    CefString(&settings.locales_dir_path) = locales;
    CefString(&settings.root_cache_path) = cache_root;
    CefString(&settings.cache_path) = cache_root + "/Default";

    cef_app = new ClientWebCefApp;
    if (!CefInitialize(cef_main_args, settings, cef_app, nullptr)) {
        error_log("ClientWeb: CEF initialization failed with code %d.",
                  CefGetExitCode());
        g_free(helper_path);
        cef_app = nullptr;
        if (cef_profile_lock_fd >= 0) {
            close(cef_profile_lock_fd);
            cef_profile_lock_fd = -1;
        }
        return false;
    }
    cef_runtime_initialized = true;
    debug_log("ClientWeb: Chromium initialized from %s", resources.c_str());
    g_free(helper_path);
    return true;
}

static ClientWebCefView *cef_view_state(GtkWidget *widget)
{
    auto *holder = widget ? static_cast<CefRefPtr<ClientWebCefView> *>(
        g_object_get_data(G_OBJECT(widget), "clientweb-cef-view")) : nullptr;
    return holder ? holder->get() : nullptr;
}

static void cef_store_view(GtkWidget *widget,
                           CefRefPtr<CefRequestContext> context = nullptr)
{
    auto *state = new CefRefPtr<ClientWebCefView>(
        new ClientWebCefView(widget, context));
    g_object_set_data_full(
        G_OBJECT(widget), "clientweb-cef-view", state,
        [](gpointer data) {
            auto *holder = static_cast<CefRefPtr<ClientWebCefView> *>(data);
            if (holder && *holder && (*holder)->browser &&
                (*holder)->browser->IsValid())
                (*holder)->browser->GetHost()->CloseBrowser(true);
            delete holder;
        });
    g_signal_connect(
        widget, "destroy",
        G_CALLBACK(+[](GtkWidget *, gpointer data) {
            auto *holder = static_cast<CefRefPtr<ClientWebCefView> *>(data);
            if (!holder || !*holder)
                return;
            (*holder)->SetOwner(nullptr);
            (*holder)->widget = nullptr;
            if ((*holder)->browser && (*holder)->browser->IsValid())
                (*holder)->browser->GetHost()->CloseBrowser(true);
        }),
        state);
}

static constexpr int kOpenLinkInClientWebWindow = MENU_ID_USER_FIRST + 1;
static constexpr int kOpenImageInClientWebWindow = MENU_ID_USER_FIRST + 2;
static constexpr int kOpenLinkHere = MENU_ID_USER_FIRST + 3;
static constexpr int kDownloadLinkAs = MENU_ID_USER_FIRST + 4;
static constexpr int kOpenLinkInNewTab = MENU_ID_USER_FIRST + 5;
static constexpr int kOpenLinkInPrivateWindow = MENU_ID_USER_FIRST + 6;
static constexpr int kCopyLinkAddress = MENU_ID_USER_FIRST + 7;

struct CefGtkContextMenuItem {
    CefMenuModel::MenuItemType type = MENUITEMTYPE_NONE;
    int command_id = -1;
    std::string label;
    bool enabled = true;
    bool checked = false;
    std::vector<CefGtkContextMenuItem> children;
};

struct CefGtkContextMenuState {
    CefRefPtr<CefRunContextMenuCallback> callback;
    CefRefPtr<ClientWebCefView> view;
    bool completed = false;
};

struct CefGtkContextMenuRequest {
    CefRefPtr<ClientWebCefView> view;
    CefRefPtr<CefRunContextMenuCallback> callback;
    std::vector<CefGtkContextMenuItem> items;
    int x = 0;
    int y = 0;
    bool has_link = false;
    bool has_image = false;
};

static std::vector<CefGtkContextMenuItem> snapshot_cef_menu_model(
    CefRefPtr<CefMenuModel> model)
{
    std::vector<CefGtkContextMenuItem> items;
    if (!model)
        return items;
    items.reserve(model->GetCount());
    for (size_t index = 0; index < model->GetCount(); ++index) {
        if (!model->IsVisibleAt(index))
            continue;
        CefGtkContextMenuItem item;
        item.type = model->GetTypeAt(index);
        item.command_id = model->GetCommandIdAt(index);
        item.label = model->GetLabelAt(index).ToString();
        item.enabled = model->IsEnabledAt(index);
        if (item.type == MENUITEMTYPE_CHECK ||
            item.type == MENUITEMTYPE_RADIO)
            item.checked = model->IsCheckedAt(index);
        if (item.type == MENUITEMTYPE_SUBMENU)
            item.children = snapshot_cef_menu_model(model->GetSubMenuAt(index));
        items.push_back(std::move(item));
    }
    return items;
}

static bool is_clientweb_context_command(int command_id)
{
    return command_id == kOpenLinkInClientWebWindow ||
           command_id == kOpenImageInClientWebWindow ||
           command_id == kOpenLinkHere ||
           command_id == kDownloadLinkAs ||
           command_id == kOpenLinkInNewTab ||
           command_id == kOpenLinkInPrivateWindow ||
           command_id == kCopyLinkAddress;
}

static void remove_clientweb_context_items(
    std::vector<CefGtkContextMenuItem> &items)
{
    bool removed = false;
    while (!items.empty() &&
           is_clientweb_context_command(items.back().command_id)) {
        items.pop_back();
        removed = true;
    }
    if (removed && !items.empty() &&
        items.back().type == MENUITEMTYPE_SEPARATOR)
        items.pop_back();
}

class CefGtkContextMenuResponseTask final : public CefTask {
public:
    CefGtkContextMenuResponseTask(
        CefRefPtr<CefRunContextMenuCallback> callback, int command_id)
        : callback_(callback), command_id_(command_id) {}

    void Execute() override
    {
        if (!callback_)
            return;
        if (command_id_ < 0)
            callback_->Cancel();
        else
            callback_->Continue(command_id_, EVENTFLAG_NONE);
    }

private:
    CefRefPtr<CefRunContextMenuCallback> callback_;
    int command_id_;
    IMPLEMENT_REFCOUNTING(CefGtkContextMenuResponseTask);
};

static void respond_to_cef_context_menu(
    CefRefPtr<CefRunContextMenuCallback> callback, int command_id)
{
    if (callback &&
        !CefPostTask(TID_UI,
                     new CefGtkContextMenuResponseTask(callback, command_id)))
        error_log("ClientWeb: could not post the CEF context-menu response.");
}

static void complete_cef_gtk_context_menu(CefGtkContextMenuState *state,
                                          int command_id)
{
    if (!state || state->completed)
        return;
    state->completed = true;
    debug_log("CEF GTK menu response command=%d", command_id);
    respond_to_cef_context_menu(state->callback, command_id);
}

static void on_cef_gtk_context_menu_item_activated(GtkMenuItem *item,
                                                    gpointer data)
{
    auto *state = static_cast<CefGtkContextMenuState *>(data);
    const int encoded_command = GPOINTER_TO_INT(
        g_object_get_data(G_OBJECT(item), "cef-context-menu-command"));
    if (encoded_command > 0)
        complete_cef_gtk_context_menu(state, encoded_command - 1);
}

static void append_gtk_context_command(GtkWidget *menu,
                                       CefGtkContextMenuState *state,
                                       int command_id,
                                       const char *label)
{
    GtkWidget *item = gtk_menu_item_new_with_label(label);
    gtk_widget_set_size_request(item, -1, 28);
    g_object_set_data(G_OBJECT(item), "cef-context-menu-command",
                      GINT_TO_POINTER(command_id + 1));
    g_signal_connect(item, "activate",
                     G_CALLBACK(on_cef_gtk_context_menu_item_activated), state);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
}

static void style_cef_context_menu(GtkWidget *menu)
{
    static bool provider_installed = false;
    gtk_style_context_add_class(gtk_widget_get_style_context(menu),
                                "clientweb-cef-context-menu");
    if (provider_installed)
        return;

    GdkScreen *screen = gdk_screen_get_default();
    if (!screen)
        return;
    static constexpr const char *css =
        "menu.clientweb-cef-context-menu {"
        " background-color: #202830; color: #f6f3ec;"
        " border: 1px solid #58636c;"
        "}"
        "menu.clientweb-cef-context-menu menuitem,"
        "menu.clientweb-cef-context-menu menuitem label {"
        " color: #f6f3ec; background-color: #202830;"
        " min-height: 28px; padding: 4px 10px;"
        "}"
        "menu.clientweb-cef-context-menu menuitem:hover {"
        " color: #ffffff; background-color: #405462;"
        "}"
        "menu.clientweb-cef-context-menu separator {"
        " background-color: #58636c; min-height: 1px;"
        "}";
    GtkCssProvider *provider = gtk_css_provider_new();
    GError *error = nullptr;
    if (gtk_css_provider_load_from_data(provider, css, -1, &error)) {
        gtk_style_context_add_provider_for_screen(
            screen, GTK_STYLE_PROVIDER(provider),
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        provider_installed = true;
    } else {
        error_log("ClientWeb: context menu styling failed: %s",
                  error ? error->message : "unknown CSS error");
    }
    if (error)
        g_error_free(error);
    g_object_unref(provider);
}

static void debug_log_gtk_context_menu_rows(GtkWidget *menu)
{
    if (!debug_enabled())
        return;
    GList *rows = gtk_container_get_children(GTK_CONTAINER(menu));
    debug_log("CEF GTK menu rows=%u", g_list_length(rows));
    guint index = 0;
    for (GList *row = rows; row; row = row->next, ++index) {
        GtkWidget *item = GTK_WIDGET(row->data);
        const gchar *label = GTK_IS_MENU_ITEM(item) ?
            gtk_menu_item_get_label(GTK_MENU_ITEM(item)) : nullptr;
        debug_log("CEF GTK menu row=%u visible=%d label=%s", index,
                  gtk_widget_get_visible(item),
                  label && *label ? label : "(separator-or-empty)");
    }
    g_list_free(rows);
}

static GtkWidget *build_gtk_context_menu(
    const std::vector<CefGtkContextMenuItem> &items,
    CefGtkContextMenuState *state)
{
    GtkWidget *menu = gtk_menu_new();
    for (const CefGtkContextMenuItem &item_data : items) {
        GtkWidget *item = nullptr;
        switch (item_data.type) {
        case MENUITEMTYPE_SEPARATOR:
            item = gtk_separator_menu_item_new();
            break;
        case MENUITEMTYPE_COMMAND:
            item = gtk_menu_item_new_with_label(item_data.label.c_str());
            break;
        case MENUITEMTYPE_CHECK:
        case MENUITEMTYPE_RADIO:
            item = gtk_check_menu_item_new_with_label(item_data.label.c_str());
            gtk_check_menu_item_set_active(
                GTK_CHECK_MENU_ITEM(item), item_data.checked);
            if (item_data.type == MENUITEMTYPE_RADIO)
                gtk_check_menu_item_set_draw_as_radio(
                    GTK_CHECK_MENU_ITEM(item), TRUE);
            break;
        case MENUITEMTYPE_SUBMENU: {
            item = gtk_menu_item_new_with_label(item_data.label.c_str());
            GtkWidget *submenu =
                build_gtk_context_menu(item_data.children, state);
            gtk_menu_item_set_submenu(GTK_MENU_ITEM(item), submenu);
            break;
        }
        default:
            continue;
        }
        if (item_data.type != MENUITEMTYPE_SEPARATOR) {
            gtk_widget_set_sensitive(item, item_data.enabled);
            gtk_widget_set_size_request(item, -1, 28);
            if ((item_data.type == MENUITEMTYPE_COMMAND ||
                 item_data.type == MENUITEMTYPE_CHECK ||
                 item_data.type == MENUITEMTYPE_RADIO) &&
                item_data.command_id >= 0) {
                g_object_set_data(
                    G_OBJECT(item), "cef-context-menu-command",
                    GINT_TO_POINTER(item_data.command_id + 1));
                g_signal_connect(
                    item, "activate",
                    G_CALLBACK(on_cef_gtk_context_menu_item_activated), state);
            }
        }
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    return menu;
}

static void destroy_cef_gtk_context_menu_state(gpointer data)
{
    delete static_cast<CefGtkContextMenuState *>(data);
}

static void on_cef_gtk_context_menu_destroy(GtkWidget *, gpointer data)
{
    auto *state = static_cast<CefGtkContextMenuState *>(data);
    complete_cef_gtk_context_menu(state, -1);
    if (state->view)
        state->view->context_menu_visible = false;
}

static void on_cef_gtk_context_menu_selection_done(GtkMenuShell *menu,
                                                    gpointer)
{
    gtk_widget_destroy(GTK_WIDGET(menu));
}

static GdkEvent *make_context_menu_trigger_event(GdkWindow *window,
                                                  gint x, gint y)
{
    GdkEvent *event = gdk_event_new(GDK_BUTTON_PRESS);
    auto *button = reinterpret_cast<GdkEventButton *>(event);
    button->window = GDK_WINDOW(g_object_ref(window));
    button->send_event = TRUE;
    button->time = gtk_get_current_event_time();
    button->x = x;
    button->y = y;
    button->button = 3;
    GdkDisplay *display = gdk_window_get_display(window);
    GdkSeat *seat = display ? gdk_display_get_default_seat(display) : nullptr;
    GdkDevice *device = seat ? gdk_seat_get_pointer(seat) : nullptr;
    if (device) {
        button->device = device;
        gdk_event_set_device(event, device);
    }
    gint root_x = 0;
    gint root_y = 0;
    gdk_window_get_origin(window, &root_x, &root_y);
    button->x_root = root_x + x;
    button->y_root = root_y + y;
    return event;
}

static gboolean show_cef_gtk_context_menu(gpointer data)
{
    std::unique_ptr<CefGtkContextMenuRequest> request(
        static_cast<CefGtkContextMenuRequest *>(data));
    if (!request->view || !request->view->widget || !request->callback ||
        (request->items.empty() && !request->has_link && !request->has_image)) {
        respond_to_cef_context_menu(request->callback, -1);
        return G_SOURCE_REMOVE;
    }

    auto *state = new CefGtkContextMenuState;
    state->callback = request->callback;
    state->view = request->view;
    state->view->context_menu_visible = true;
    GtkWidget *menu = build_gtk_context_menu(request->items, state);
    const bool has_default_items = !request->items.empty();
    if ((request->has_link || request->has_image) && has_default_items &&
        request->items.back().type != MENUITEMTYPE_SEPARATOR)
        gtk_menu_shell_append(GTK_MENU_SHELL(menu),
                              gtk_separator_menu_item_new());
    if (request->has_link) {
        append_gtk_context_command(menu, state, kOpenLinkHere,
                                   "Open Link in This Tab");
        append_gtk_context_command(menu, state, kOpenLinkInNewTab,
                                   "Open in New Tab");
        append_gtk_context_command(menu, state,
                                   kOpenLinkInClientWebWindow,
                                   "Open Link in New Window");
        append_gtk_context_command(menu, state, kOpenLinkInPrivateWindow,
                                   "Open Link in Private Window");
        append_gtk_context_command(menu, state, kCopyLinkAddress,
                                   "Copy Link Address");
        append_gtk_context_command(menu, state, kDownloadLinkAs,
                                   "Save Link As...");
    }
    if (request->has_image)
        append_gtk_context_command(menu, state,
                                   kOpenImageInClientWebWindow,
                                   "Open Image in New Window");
    g_object_set_data_full(G_OBJECT(menu), "cef-context-menu-state", state,
                           destroy_cef_gtk_context_menu_state);
    g_signal_connect(menu, "selection-done",
                     G_CALLBACK(on_cef_gtk_context_menu_selection_done),
                     nullptr);
    g_signal_connect(menu, "destroy",
                     G_CALLBACK(on_cef_gtk_context_menu_destroy), state);
    gtk_menu_attach_to_widget(GTK_MENU(menu), request->view->widget, nullptr);
    style_cef_context_menu(menu);
    gtk_widget_show_all(menu);
    debug_log_gtk_context_menu_rows(menu);

    GdkEvent *trigger_event =
        request->view->TakeContextMenuTriggerEvent();
    if (!trigger_event) {
        GdkWindow *view_window =
            gtk_widget_get_window(request->view->widget);
        if (view_window && GDK_IS_WINDOW(view_window))
            trigger_event = make_context_menu_trigger_event(
                view_window, request->x, request->y);
    }
    if (trigger_event) {
        if (debug_enabled())
            debug_log("CEF GTK popup pointer trigger-type=%d",
                      trigger_event->type);
        gtk_menu_popup_at_pointer(GTK_MENU(menu), trigger_event);
        gdk_event_free(trigger_event);
    } else {
        error_log("ClientWeb: cannot anchor GTK context menu to its view.");
        gtk_widget_destroy(menu);
    }
    return G_SOURCE_REMOVE;
}

static CefRefPtr<CefRequestContext> cef_context_from_holder(void *holder);

static GtkWidget *cef_new_view()
{
    GtkWidget *widget = gtk_drawing_area_new();
    gtk_widget_set_can_focus(widget, TRUE);
    cef_store_view(widget);
    return widget;
}

static GtkWidget *cef_new_view_with_context(void *holder)
{
    GtkWidget *widget = gtk_drawing_area_new();
    gtk_widget_set_can_focus(widget, TRUE);
    cef_store_view(widget, cef_context_from_holder(holder));
    return widget;
}

static GtkWidget *cef_new_view_with_related_view(GtkWidget *related)
{
    CefRefPtr<CefRequestContext> context;
    if (ClientWebCefView *state = cef_view_state(related))
        context = state->context;
    GtkWidget *widget = gtk_drawing_area_new();
    gtk_widget_set_can_focus(widget, TRUE);
    cef_store_view(widget, context);
    return widget;
}

static void *cef_new_ephemeral_context()
{
    CefRequestContextSettings settings;
    CefRefPtr<CefRequestContext> context =
        CefRequestContext::CreateContext(settings, nullptr);
    if (!context)
        return nullptr;
    GObject *holder = G_OBJECT(g_object_new(G_TYPE_OBJECT, nullptr));
    auto *context_ref = new CefRefPtr<CefRequestContext>(context);
    g_object_set_data_full(
        holder, "clientweb-cef-context", context_ref,
        [](gpointer data) {
            delete static_cast<CefRefPtr<CefRequestContext> *>(data);
        });
    return holder;
}

static void cef_load_uri(GtkWidget *widget, const gchar *uri)
{
    if (ClientWebCefView *state = cef_view_state(widget))
        state->LoadUri(uri ? uri : "about:blank");
}

static void cef_go_back(GtkWidget *widget)
{
    if (ClientWebCefView *state = cef_view_state(widget))
        state->GoBack();
}

static gboolean cef_can_go_back(GtkWidget *widget)
{
    ClientWebCefView *state = cef_view_state(widget);
    return state && state->CanGoBack();
}

static void cef_go_forward(GtkWidget *widget)
{
    if (ClientWebCefView *state = cef_view_state(widget))
        state->GoForward();
}

static gboolean cef_can_go_forward(GtkWidget *widget)
{
    ClientWebCefView *state = cef_view_state(widget);
    return state && state->CanGoForward();
}

static void cef_reload(GtkWidget *widget)
{
    if (ClientWebCefView *state = cef_view_state(widget))
        state->Reload();
}

static void cef_terminate_web_process(GtkWidget *widget)
{
    if (ClientWebCefView *state = cef_view_state(widget))
        state->TerminateRenderer();
}

static gdouble cef_get_zoom_level(GtkWidget *widget)
{
    ClientWebCefView *state = cef_view_state(widget);
    return state ? state->GetZoomLevel() : 0.0;
}

static void cef_set_zoom_level(GtkWidget *widget, gdouble level)
{
    if (ClientWebCefView *state = cef_view_state(widget))
        state->SetZoomLevel(level);
}

static void cef_stop_loading(GtkWidget *widget)
{
    if (ClientWebCefView *state = cef_view_state(widget))
        state->Stop();
}

static const gchar *cef_get_uri(GtkWidget *widget)
{
    ClientWebCefView *state = cef_view_state(widget);
    return state ? state->GetUri() : "";
}

static const gchar *cef_get_title(GtkWidget *widget)
{
    ClientWebCefView *state = cef_view_state(widget);
    return state ? state->GetTitle() : "";
}

static CefRefPtr<CefRequestContext> cef_context_from_holder(void *holder)
{
    if (!holder || !G_IS_OBJECT(holder))
        return nullptr;
    auto *context = static_cast<CefRefPtr<CefRequestContext> *>(
        g_object_get_data(G_OBJECT(holder), "clientweb-cef-context"));
    return context ? *context : nullptr;
}

static gboolean cef_queue_draw_dispatch(gpointer data)
{
    auto *holder = static_cast<CefRefPtr<ClientWebCefView> *>(data);
    if (holder && *holder && (*holder)->widget)
        gtk_widget_queue_draw((*holder)->widget);
    delete holder;
    return G_SOURCE_REMOVE;
}

static void cef_view_queue_draw(ClientWebCefView *state)
{
    if (!state)
        return;
    g_main_context_invoke(
        nullptr, cef_queue_draw_dispatch,
        new CefRefPtr<ClientWebCefView>(state));
}

ClientWebCefView::ClientWebCefView(
    GtkWidget *view_widget, CefRefPtr<CefRequestContext> request_context)
    : context(request_context), widget(view_widget)
{
    if (widget)
        g_object_add_weak_pointer(G_OBJECT(widget),
                                  reinterpret_cast<gpointer *>(&widget));
}

ClientWebCefView::~ClientWebCefView()
{
    std::lock_guard<std::mutex> lock(context_menu_event_mutex_);
    if (context_menu_trigger_event_)
        gdk_event_free(context_menu_trigger_event_);
}

GdkEvent *ClientWebCefView::TakeContextMenuTriggerEvent()
{
    std::lock_guard<std::mutex> lock(context_menu_event_mutex_);
    GdkEvent *event = context_menu_trigger_event_;
    context_menu_trigger_event_ = nullptr;
    return event;
}

void ClientWebCefView::CreateBrowser()
{
    if (browser || !widget || !gtk_widget_get_realized(widget) ||
        width_.load() <= 1 || height_.load() <= 1)
        return;

    CefWindowInfo window_info;
    CefWindowHandle parent = 0;
#ifdef GDK_WINDOWING_X11
    GdkWindow *window = gtk_widget_get_window(widget);
    if (window && GDK_IS_X11_DISPLAY(gdk_window_get_display(window)))
        parent = gdk_x11_window_get_xid(window);
#endif
    window_info.SetAsWindowless(parent);
    CefBrowserSettings settings;
    settings.background_color = CefColorSetARGB(255, 255, 255, 255);
    settings.windowless_frame_rate = 60;
    const bool created = CefBrowserHost::CreateBrowser(
        window_info, this, "about:blank", settings, nullptr, context);
    if (!created)
        error_log("ClientWeb: CEF rejected browser creation.");
}

void ClientWebCefView::LoadUri(const std::string &uri)
{
    uri_ = uri;
    if (browser && browser->GetMainFrame())
        browser->GetMainFrame()->LoadURL(uri);
    else
        pending_uri_ = uri;
}

void ClientWebCefView::GoBack()
{
    if (browser && browser->CanGoBack())
        browser->GoBack();
}

bool ClientWebCefView::CanGoBack() const
{
    return browser && browser->CanGoBack();
}

void ClientWebCefView::GoForward()
{
    if (browser && browser->CanGoForward())
        browser->GoForward();
}

bool ClientWebCefView::CanGoForward() const
{
    return browser && browser->CanGoForward();
}

void ClientWebCefView::Reload()
{
    if (browser)
        browser->Reload();
}

void ClientWebCefView::Stop()
{
    if (browser)
        browser->StopLoad();
}

gdouble ClientWebCefView::GetZoomLevel() const
{
    return browser ? browser->GetHost()->GetZoomLevel() : 0.0;
}

void ClientWebCefView::SetZoomLevel(gdouble level)
{
    if (browser)
        browser->GetHost()->SetZoomLevel(level);
}

void ClientWebCefView::Resize(int width, int height)
{
    width_.store(std::max(1, width));
    height_.store(std::max(1, height));
    if (browser)
        browser->GetHost()->WasResized();
}

gboolean ClientWebCefView::Draw(cairo_t *cr)
{
    std::lock_guard<std::mutex> lock(frame_mutex_);
    if (frame_.empty() || frame_width_ <= 0 || frame_height_ <= 0)
        return FALSE;
    bool expected = false;
    if (first_draw_logged_.compare_exchange_strong(expected, true) &&
        debug_enabled())
        debug_log("CEF GTK draw active at %dx%d", frame_width_, frame_height_);
    cairo_surface_t *surface = cairo_image_surface_create_for_data(
        frame_.data(), CAIRO_FORMAT_ARGB32, frame_width_, frame_height_,
        frame_width_ * 4);
    GtkAllocation allocation;
    gtk_widget_get_allocation(widget, &allocation);
    cairo_save(cr);
    cairo_scale(cr,
                static_cast<double>(allocation.width) / frame_width_,
                static_cast<double>(allocation.height) / frame_height_);
    cairo_set_source_surface(cr, surface, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_surface_destroy(surface);
    return TRUE;
}

void ClientWebCefView::OnAfterCreated(CefRefPtr<CefBrowser> new_browser)
{
    browser = new_browser;
    browser->GetHost()->WasResized();
    browser->GetHost()->Invalidate(PET_VIEW);
    if (!pending_uri_.empty()) {
        browser->GetMainFrame()->LoadURL(pending_uri_);
        pending_uri_.clear();
    }
}

void ClientWebCefView::OnBeforeClose(CefRefPtr<CefBrowser>)
{
    browser = nullptr;
}

struct CefUiEvent {
    CefRefPtr<ClientWebCefView> view;
    gint type;
    gint code = 0;
    std::string text;
};

static GdkCursorType cef_cursor_type_to_gdk(int type)
{
    switch (type) {
    case CT_CROSS: return GDK_CROSS;
    case CT_HAND: return GDK_HAND2;
    case CT_IBEAM: return GDK_XTERM;
    case CT_WAIT:
    case CT_PROGRESS: return GDK_WATCH;
    case CT_HELP: return GDK_QUESTION_ARROW;
    case CT_EASTRESIZE:
    case CT_WESTRESIZE:
    case CT_EASTWESTRESIZE:
    case CT_COLUMNRESIZE: return GDK_SB_H_DOUBLE_ARROW;
    case CT_NORTHRESIZE:
    case CT_SOUTHRESIZE:
    case CT_NORTHSOUTHRESIZE:
    case CT_ROWRESIZE: return GDK_SB_V_DOUBLE_ARROW;
    case CT_MOVE:
    case CT_MIDDLEPANNING:
    case CT_GRABBING: return GDK_FLEUR;
    case CT_COPY:
    case CT_ALIAS: return GDK_HAND2;
    case CT_NODROP:
    case CT_NOTALLOWED: return GDK_X_CURSOR;
    case CT_GRAB: return GDK_HAND1;
    case CT_POINTER:
    case CT_NONE:
    default: return GDK_LEFT_PTR;
    }
}

static gboolean dispatch_cef_ui_event(gpointer data)
{
    std::unique_ptr<CefUiEvent> event(static_cast<CefUiEvent *>(data));
    ClientWebCefView *view = event->view.get();
    if (!view || !view->widget || !view->owner_ || view->owner_->closing)
        return G_SOURCE_REMOVE;
    switch (event->type) {
    case 0:
    case 2:
    case 3:
        if (event->type == 2)
            view->uri_ = event->text;
        on_load_changed(view->widget, event->type, view->owner_);
        break;
    case 4:
        view->title_ = event->text;
        on_title_changed(G_OBJECT(view->widget), nullptr, view->owner_);
        break;
    case 5: {
        GError *error = g_error_new_literal(
            g_quark_from_static_string("clientweb-cef"), event->code,
            event->text.c_str());
        on_load_failed(view->widget, event->code, view->uri_.c_str(),
                       error, view->owner_);
        g_error_free(error);
        break;
    }
    case 6:
        on_web_process_terminated(view->widget, event->code, view->owner_);
        break;
    case 7: {
        view->owner_->web_process_unresponsive = true;
        set_download_status(
            view->owner_,
            "Web page is unresponsive; restarting shortly (F5 to retry).");
        if (BrowserSubtab *subtab =
                find_browser_subtab(view->owner_, view->widget)) {
            if (!subtab->automatic_recovery_used) {
                subtab->automatic_recovery_used = true;
                subtab->automatic_recovery_reload_pending = true;
                subtab->reload_after_process_termination = true;
            }
        }
        break;
    }
    case 8:
        view->owner_->web_process_unresponsive = false;
        if (BrowserSubtab *subtab =
                find_browser_subtab(view->owner_, view->widget)) {
            subtab->automatic_recovery_used = false;
            subtab->automatic_recovery_reload_pending = false;
        }
        if (view->owner_->download_status) {
            const gchar *status = gtk_label_get_text(
                GTK_LABEL(view->owner_->download_status));
            if (g_strcmp0(status,
                          "Web page is unresponsive; restarting shortly (F5 to retry).") == 0)
                gtk_widget_hide(view->owner_->download_status);
        }
        break;
    case 9:
        if (view->widget && gtk_widget_get_realized(view->widget)) {
            GdkWindow *window = gtk_widget_get_window(view->widget);
            if (window) {
                GdkCursor *cursor = gdk_cursor_new_for_display(
                    gdk_window_get_display(window),
                    cef_cursor_type_to_gdk(event->code));
                gdk_window_set_cursor(window, cursor);
                if (cursor)
                    g_object_unref(cursor);
            }
        }
        break;
    }
    return G_SOURCE_REMOVE;
}

static void queue_cef_ui_event(ClientWebCefView *view, gint type,
                               const std::string &text = std::string(),
                               gint code = 0)
{
    auto *event = new CefUiEvent;
    event->view = view;
    event->type = type;
    event->text = text;
    event->code = code;
    g_main_context_invoke(nullptr, dispatch_cef_ui_event, event);
}

class TerminateUnresponsiveRenderer final : public CefTask {
public:
    TerminateUnresponsiveRenderer(
        CefRefPtr<ClientWebCefView> view,
        CefRefPtr<CefUnresponsiveProcessCallback> callback)
        : view_(view), callback_(callback) {}

    void Execute() override
    {
        if (!view_ || !view_->RendererUnresponsive() || !callback_)
            return;
        if (view_->owner_ && view_->widget == view_->owner_->web_view)
            callback_->Terminate();
        else
            callback_->Wait();
    }

private:
    CefRefPtr<ClientWebCefView> view_;
    CefRefPtr<CefUnresponsiveProcessCallback> callback_;
    IMPLEMENT_REFCOUNTING(TerminateUnresponsiveRenderer);
};

void ClientWebCefView::TerminateRenderer()
{
    if (hang_callback_)
        CefPostTask(TID_UI,
                    new TerminateUnresponsiveRenderer(this, hang_callback_));
}

bool ClientWebCefView::OnRenderProcessUnresponsive(
    CefRefPtr<CefBrowser>, CefRefPtr<CefUnresponsiveProcessCallback> callback)
{
    if (!owner_ || widget != owner_->web_view || !callback)
        return false;
    renderer_unresponsive_.store(true);
    hang_callback_ = callback;
    queue_cef_ui_event(this, 7);
    CefPostDelayedTask(TID_UI,
        new TerminateUnresponsiveRenderer(this, callback), 3000);
    return true;
}

void ClientWebCefView::OnRenderProcessResponsive(CefRefPtr<CefBrowser>)
{
    renderer_unresponsive_.store(false);
    hang_callback_ = nullptr;
    queue_cef_ui_event(this, 8);
}

void ClientWebCefView::OnLoadStart(CefRefPtr<CefBrowser>,
                                   CefRefPtr<CefFrame> frame,
                                   TransitionType)
{
    if (frame->IsMain())
        queue_cef_ui_event(this, 0);
}

void ClientWebCefView::OnLoadEnd(CefRefPtr<CefBrowser>,
                                 CefRefPtr<CefFrame> frame,
                                 int)
{
    if (frame->IsMain()) {
        frame->ExecuteJavaScript(R"JS(
(() => {
  let hoveredVideo = null;
  const findVideo = (node) => {
    while (node && node !== document) {
      if (node instanceof HTMLVideoElement) return node;
      node = node.parentNode || node.host || null;
    }
    return null;
  };
  document.addEventListener("pointerover", (event) => {
    const video = findVideo(event.target);
    if (video) hoveredVideo = video;
  }, true);
  document.addEventListener("focusin", (event) => {
    const video = findVideo(event.target);
    if (video) hoveredVideo = video;
  }, true);
  document.addEventListener("keydown", (event) => {
    if (event.key !== "ArrowLeft" && event.key !== "ArrowRight") return;
    const active = document.activeElement;
    if (active && (active.isContentEditable ||
        /^(INPUT|TEXTAREA|SELECT)$/.test(active.tagName))) return;
    const pageFocused = !active || active === document.body ||
                        active === document.documentElement;
    const video = findVideo(active) || (pageFocused && hoveredVideo &&
        hoveredVideo.isConnected ? hoveredVideo : null);
    if (!video || !Number.isFinite(video.duration)) return;
    event.preventDefault();
    event.stopPropagation();
    const delta = event.key === "ArrowRight" ? 5 : -5;
    video.currentTime = Math.max(0, Math.min(video.duration,
                                             video.currentTime + delta));
  }, true);
})();
)JS", frame->GetURL(), 0);
        queue_cef_ui_event(this, 3);
    }
}

void ClientWebCefView::OnLoadError(CefRefPtr<CefBrowser>,
                                   CefRefPtr<CefFrame> frame,
                                   ErrorCode code,
                                   const CefString &text,
                                   const CefString &failed_url)
{
    if (!frame->IsMain())
        return;
    queue_cef_ui_event(this, 5, text.ToString(), static_cast<gint>(code));
    (void)failed_url;
}

void ClientWebCefView::OnAddressChange(CefRefPtr<CefBrowser>,
                                       CefRefPtr<CefFrame> frame,
                                       const CefString &url)
{
    if (!frame->IsMain())
        return;
    queue_cef_ui_event(this, 2, url.ToString());
}

void ClientWebCefView::OnTitleChange(CefRefPtr<CefBrowser>,
                                     const CefString &title)
{
    queue_cef_ui_event(this, 4, title.ToString());
}

bool ClientWebCefView::OnCursorChange(
    CefRefPtr<CefBrowser>, CefCursorHandle, cef_cursor_type_t type,
    const CefCursorInfo &)
{
    queue_cef_ui_event(this, 9, std::string(), static_cast<gint>(type));
    return true;
}

void ClientWebCefView::GetViewRect(CefRefPtr<CefBrowser>, CefRect &rect)
{
    rect = CefRect(0, 0, std::max(1, width_.load()),
                   std::max(1, height_.load()));
}

void ClientWebCefView::OnPaint(CefRefPtr<CefBrowser>, PaintElementType type,
                               const RectList &, const void *buffer,
                               int width, int height)
{
    if (type != PET_VIEW || width <= 0 || height <= 0)
        return;
    bool expected = false;
    if (first_paint_logged_.compare_exchange_strong(expected, true) &&
        debug_enabled())
        debug_log("CEF off-screen frame received at %dx%d", width, height);
    {
        std::lock_guard<std::mutex> lock(frame_mutex_);
        frame_.assign(static_cast<const unsigned char *>(buffer),
                      static_cast<const unsigned char *>(buffer) +
                          static_cast<size_t>(width) * height * 4);
        frame_width_ = width;
        frame_height_ = height;
    }
    cef_view_queue_draw(this);
}

void ClientWebCefView::SendMouseMove(GdkEventMotion *event)
{
    if (!browser || !event)
        return;
    CefMouseEvent mouse;
    mouse.x = static_cast<int>(event->x);
    mouse.y = static_cast<int>(event->y);
    mouse.modifiers = 0;
    if (event->state & GDK_SHIFT_MASK)
        mouse.modifiers |= EVENTFLAG_SHIFT_DOWN;
    if (event->state & GDK_CONTROL_MASK)
        mouse.modifiers |= EVENTFLAG_CONTROL_DOWN;
    if (event->state & GDK_MOD1_MASK)
        mouse.modifiers |= EVENTFLAG_ALT_DOWN;
    if (event->state & GDK_BUTTON1_MASK)
        mouse.modifiers |= EVENTFLAG_LEFT_MOUSE_BUTTON;
    if (event->state & GDK_BUTTON2_MASK)
        mouse.modifiers |= EVENTFLAG_MIDDLE_MOUSE_BUTTON;
    if (event->state & GDK_BUTTON3_MASK)
        mouse.modifiers |= EVENTFLAG_RIGHT_MOUSE_BUTTON;
    browser->GetHost()->SendMouseMoveEvent(mouse, false);
}

void ClientWebCefView::SendMouseButton(GdkEventButton *event, bool pressed)
{
    if (!browser || !event)
        return;
    if (pressed && event->button == 3) {
        GdkEvent *copy = gdk_event_copy(
            reinterpret_cast<const GdkEvent *>(event));
        std::lock_guard<std::mutex> lock(context_menu_event_mutex_);
        if (context_menu_trigger_event_)
            gdk_event_free(context_menu_trigger_event_);
        context_menu_trigger_event_ = copy;
    }
    CefMouseEvent mouse;
    mouse.x = static_cast<int>(event->x);
    mouse.y = static_cast<int>(event->y);
    mouse.modifiers = 0;
    if (event->state & GDK_SHIFT_MASK)
        mouse.modifiers |= EVENTFLAG_SHIFT_DOWN;
    if (event->state & GDK_CONTROL_MASK)
        mouse.modifiers |= EVENTFLAG_CONTROL_DOWN;
    if (event->state & GDK_MOD1_MASK)
        mouse.modifiers |= EVENTFLAG_ALT_DOWN;
    CefBrowserHost::MouseButtonType button = MBT_LEFT;
    if (event->button == 2)
        button = MBT_MIDDLE;
    else if (event->button == 3)
        button = MBT_RIGHT;
    const int click_count = event->type == GDK_2BUTTON_PRESS ? 2 :
        event->type == GDK_3BUTTON_PRESS ? 3 : 1;
    browser->GetHost()->SendMouseClickEvent(mouse, button, !pressed,
                                            click_count);
}

void ClientWebCefView::SendScroll(GdkEventScroll *event)
{
    if (!browser || !event)
        return;
    CefMouseEvent mouse;
    mouse.x = static_cast<int>(event->x);
    mouse.y = static_cast<int>(event->y);
    mouse.modifiers = 0;
    if (event->state & GDK_SHIFT_MASK)
        mouse.modifiers |= EVENTFLAG_SHIFT_DOWN;
    if (event->state & GDK_CONTROL_MASK)
        mouse.modifiers |= EVENTFLAG_CONTROL_DOWN;
    if (event->state & GDK_MOD1_MASK)
        mouse.modifiers |= EVENTFLAG_ALT_DOWN;
    int delta_y = 0;
    if (event->direction == GDK_SCROLL_UP)
        delta_y = 120;
    else if (event->direction == GDK_SCROLL_DOWN)
        delta_y = -120;
    else if (event->direction == GDK_SCROLL_LEFT)
        browser->GetHost()->SendMouseWheelEvent(mouse, -120, 0);
    else if (event->direction == GDK_SCROLL_RIGHT)
        browser->GetHost()->SendMouseWheelEvent(mouse, 120, 0);
    else if (event->direction == GDK_SCROLL_SMOOTH) {
        gdouble delta_x = event->delta_x;
        gdouble delta_y = event->delta_y;
        if (!gdk_event_get_scroll_deltas(reinterpret_cast<GdkEvent *>(event),
                                         &delta_x, &delta_y)) {
            delta_x = event->delta_x;
            delta_y = event->delta_y;
        }
        const int wheel_x = static_cast<int>(std::lround(delta_x * 120.0));
        const int wheel_y = static_cast<int>(std::lround(-delta_y * 120.0));
        if (debug_enabled()) {
            const gint64 now = g_get_monotonic_time();
            if (now - debug_last_wheel_log_us_ >= 500000) {
                debug_log("CEF smooth wheel tab=%u gdk-delta=%.4f,%.4f "
                          "cef-delta=%d,%d",
                          owner_ ? owner_->tab_id : 0,
                          delta_x, delta_y, wheel_x, wheel_y);
                debug_last_wheel_log_us_ = now;
            }
        }
        browser->GetHost()->SendMouseWheelEvent(mouse, wheel_x, wheel_y);
        return;
    }
    if (delta_y)
        browser->GetHost()->SendMouseWheelEvent(mouse, 0, delta_y);
}

void ClientWebCefView::SendFocus(bool focused)
{
    if (browser && (focused || !context_menu_visible))
        browser->GetHost()->SetFocus(focused);
}

void ClientWebCefView::SendKey(GdkEventKey *event, bool pressed)
{
    if (!browser || !event)
        return;
    if (debug_enabled())
        debug_log("CEF key forwarded tab=%u phase=%s",
                  owner_ ? owner_->tab_id : 0, pressed ? "press" : "release");
    CefKeyEvent key;
    key.type = pressed ? KEYEVENT_KEYDOWN : KEYEVENT_KEYUP;
    switch (event->keyval) {
    case GDK_KEY_Left: key.windows_key_code = 37; break;
    case GDK_KEY_Up: key.windows_key_code = 38; break;
    case GDK_KEY_Right: key.windows_key_code = 39; break;
    case GDK_KEY_Down: key.windows_key_code = 40; break;
    case GDK_KEY_Home: key.windows_key_code = 36; break;
    case GDK_KEY_End: key.windows_key_code = 35; break;
    case GDK_KEY_Page_Up: key.windows_key_code = 33; break;
    case GDK_KEY_Page_Down: key.windows_key_code = 34; break;
    case GDK_KEY_BackSpace: key.windows_key_code = 8; break;
    case GDK_KEY_Tab: key.windows_key_code = 9; break;
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter: key.windows_key_code = 13; break;
    case GDK_KEY_Escape: key.windows_key_code = 27; break;
    case GDK_KEY_Delete: key.windows_key_code = 46; break;
    case GDK_KEY_F5: key.windows_key_code = 116; break;
    case GDK_KEY_Shift_L:
    case GDK_KEY_Shift_R: key.windows_key_code = 16; break;
    case GDK_KEY_Control_L:
    case GDK_KEY_Control_R: key.windows_key_code = 17; break;
    case GDK_KEY_Alt_L:
    case GDK_KEY_Alt_R: key.windows_key_code = 18; break;
    default: {
        const guint keyval = gdk_keyval_to_upper(event->keyval);
        key.windows_key_code = keyval <= 0x7f
            ? static_cast<int>(keyval)
            : static_cast<int>(gdk_keyval_to_unicode(keyval));
        break;
    }
    }
    key.native_key_code = static_cast<int>(event->hardware_keycode);
    key.is_system_key = false;
    key.modifiers = 0;
    if (event->state & GDK_SHIFT_MASK)
        key.modifiers |= EVENTFLAG_SHIFT_DOWN;
    if (event->state & GDK_CONTROL_MASK)
        key.modifiers |= EVENTFLAG_CONTROL_DOWN;
    if (event->state & GDK_MOD1_MASK)
        key.modifiers |= EVENTFLAG_ALT_DOWN;
    browser->GetHost()->SendKeyEvent(key);
    if (pressed) {
        const gunichar character = gdk_keyval_to_unicode(event->keyval);
        if (character > 0 && character <= 0xffff) {
            key.type = KEYEVENT_CHAR;
            key.character = static_cast<char16_t>(character);
            key.unmodified_character = key.character;
            key.windows_key_code = static_cast<int>(character);
            browser->GetHost()->SendKeyEvent(key);
        }
    }
}

bool ClientWebCefView::RunContextMenu(
    CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
    CefRefPtr<CefContextMenuParams> params, CefRefPtr<CefMenuModel> model,
    CefRefPtr<CefRunContextMenuCallback> callback)
{
    if (!params || !model || !callback || !widget)
        return false;

    auto *request = new CefGtkContextMenuRequest;
    request->view = this;
    request->callback = callback;
    request->items = snapshot_cef_menu_model(model);
    request->has_link = !params->GetLinkUrl().empty();
    request->has_image = !params->GetSourceUrl().empty();
    remove_clientweb_context_items(request->items);
    request->x = params->GetXCoord();
    request->y = params->GetYCoord();
    if (debug_enabled())
        debug_log("CEF GTK context menu tab=%u defaults=%zu link=%d image=%d "
                  "x=%d y=%d",
                  owner_ ? owner_->tab_id : 0, request->items.size(),
                  request->has_link, request->has_image, request->x,
                  request->y);
    if (!g_idle_add_full(G_PRIORITY_DEFAULT, show_cef_gtk_context_menu,
                         request, nullptr)) {
        respond_to_cef_context_menu(callback, -1);
        delete request;
    }
    return true;
}

void ClientWebCefView::OnBeforeContextMenu(
    CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
    CefRefPtr<CefContextMenuParams> params, CefRefPtr<CefMenuModel> model)
{
    const bool has_link = !params->GetLinkUrl().empty();
    const bool has_image = !params->GetSourceUrl().empty();
    if (debug_enabled())
        debug_log("CEF context menu tab=%u link=%d image=%d",
                  owner_ ? owner_->tab_id : 0, has_link, has_image);
    if (!has_link && !has_image)
        return;
    const bool separator_added = model->AddSeparator();
    bool current_tab_added = false;
    bool new_window_added = false;
    bool image_window_added = false;
    bool save_link_added = false;
    if (has_link) {
        current_tab_added = model->AddItem(
            kOpenLinkHere, "Open Link in This Tab");
        model->AddItem(kOpenLinkInNewTab, "Open in New Tab");
        new_window_added = model->AddItem(
            kOpenLinkInClientWebWindow, "Open Link in New Window");
        model->AddItem(kOpenLinkInPrivateWindow, "Open Link in Private Window");
        model->AddItem(kCopyLinkAddress, "Copy Link Address");
        save_link_added = model->AddItem(kDownloadLinkAs, "Save Link As...");
    }
    if (has_image)
        image_window_added = model->AddItem(
            kOpenImageInClientWebWindow,
            "Open Image in New Window");
    if (debug_enabled())
        debug_log("CEF context items tab=%u separator=%d current=%d "
                  "new-window=%d save-link=%d image-window=%d count=%zu",
                  owner_ ? owner_->tab_id : 0, separator_added,
                  current_tab_added, new_window_added, save_link_added,
                  image_window_added, model->GetCount());
}

bool ClientWebCefView::OnContextMenuCommand(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame>,
    CefRefPtr<CefContextMenuParams> params, int command_id, EventFlags)
{
    if (debug_enabled())
        debug_log("CEF context menu command tab=%u id=%d",
                  owner_ ? owner_->tab_id : 0, command_id);
    if (!owner_)
        return false;
    if (command_id == kDownloadLinkAs) {
        const std::string link = params->GetLinkUrl().ToString();
        if (!link.empty() && browser && browser->GetHost()) {
            if (debug_enabled())
                debug_log("CEF context menu save-link activated tab=%u",
                          owner_->tab_id);
            browser->GetHost()->StartDownload(link);
            return true;
        }
        return false;
    }
    if (!is_clientweb_context_command(command_id))
        return false;
    struct Action {
        CefRefPtr<ClientWebCefView> view;
        int command;
        std::string link;
        std::string image;
    };
    auto *action = new Action{this, command_id,
                             params->GetLinkUrl().ToString(),
                             params->GetSourceUrl().ToString()};
    // Always dispatch GTK actions on its main loop, retaining the view until
    // dispatch. Its owner is cleared if the tab is closed in the meantime.
    g_idle_add_full(G_PRIORITY_DEFAULT,
        [](gpointer data) -> gboolean {
            auto *action = static_cast<Action *>(data);
            ClientWeb *app = action->view->owner_;
            if (!app || app->closing || !action->view->widget)
                return G_SOURCE_REMOVE;
            app->context_link_uri = action->link;
            app->context_image_uri = action->image;
            switch (action->command) {
            case kOpenLinkHere: on_open_link_here(nullptr, nullptr, app); break;
            case kOpenLinkInNewTab: on_open_link_in_new_tab(nullptr, nullptr, app); break;
            case kOpenLinkInClientWebWindow: on_open_link_in_new_window(nullptr, nullptr, app); break;
            case kOpenLinkInPrivateWindow: on_open_link_in_private_window(nullptr, nullptr, app); break;
            case kCopyLinkAddress: on_copy_link(nullptr, nullptr, app); break;
            case kOpenImageInClientWebWindow: on_open_image_in_new_window(nullptr, nullptr, app); break;
            }
            return G_SOURCE_REMOVE;
        },
        action, [](gpointer data) { delete static_cast<Action *>(data); });
    return true;
}

bool ClientWebCefView::OnBeforePopup(
    CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int, const CefString &target_url,
    const CefString &, CefLifeSpanHandler::WindowOpenDisposition, bool user_gesture,
    const CefPopupFeatures &, CefWindowInfo &, CefRefPtr<CefClient> &,
    CefBrowserSettings &, CefRefPtr<CefDictionaryValue> &, bool *)
{
    if (!owner_ || !user_gesture || target_url.empty())
        return true;
    const bool private_mode = owner_->private_window ||
        owner_->private_mode_persistent || owner_->private_mode;
    g_main_context_invoke(
        nullptr,
        [](gpointer data) -> gboolean {
            auto *request = static_cast<std::pair<ClientWeb *, std::string> *>(data);
            if (request->first && !request->first->closing)
                create_browser_subtab(request->first, request->second.c_str(),
                                      request->first->private_mode ||
                                          request->first->private_window ||
                                          request->first->private_mode_persistent,
                                      nullptr, nullptr);
            delete request;
            return G_SOURCE_REMOVE;
        },
        new std::pair<ClientWeb *, std::string>(owner_, target_url.ToString()));
    return true;
}

static bool is_direct_video_file_url(const std::string &url)
{
    const size_t suffix = url.find_first_of("?#");
    const std::string path = url.substr(0, suffix);
    const size_t dot = path.find_last_of('.');
    const size_t slash = path.find_last_of('/');
    if (dot == std::string::npos ||
        (slash != std::string::npos && dot < slash))
        return false;
    std::string extension = path.substr(dot);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    return extension == ".mp4" || extension == ".m4v" ||
           extension == ".webm" || extension == ".mov" ||
           extension == ".mkv" || extension == ".avi" ||
           extension == ".ogv" || extension == ".mpg" ||
           extension == ".mpeg" || extension == ".3gp";
}

bool ClientWebCefView::OnBeforeBrowse(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request, bool user_gesture, bool is_redirect)
{
    if (browser && frame && frame->IsMain() && request && user_gesture &&
        !is_redirect) {
        const std::string url = request->GetURL().ToString();
        if (is_direct_video_file_url(url)) {
            if (debug_enabled())
                debug_log("CEF direct video link routed to download tab=%u",
                          owner_ ? owner_->tab_id : 0);
            browser->GetHost()->StartDownload(url);
            return true;
        }
    }
    return false;
}

bool ClientWebCefView::OnOpenURLFromTab(
    CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, const CefString &target_url,
    CefRequestHandler::WindowOpenDisposition target_disposition,
    bool user_gesture)
{
    if (!owner_ || !user_gesture || target_url.empty() ||
        target_disposition == CEF_WOD_CURRENT_TAB)
        return false;
    g_main_context_invoke(
        nullptr,
        [](gpointer data) -> gboolean {
            auto *request = static_cast<std::pair<ClientWeb *, std::string> *>(data);
            ClientWeb *app = request->first;
            if (app && !app->closing) {
                const bool private_mode = app->private_mode ||
                    app->private_window || app->private_mode_persistent;
                create_browser_subtab(app, request->second.c_str(),
                                      private_mode, nullptr, nullptr);
            }
            delete request;
            return G_SOURCE_REMOVE;
        },
        new std::pair<ClientWeb *, std::string>(owner_, target_url.ToString()));
    return true;
}

void ClientWebCefView::OnRenderProcessTerminated(
    CefRefPtr<CefBrowser>, TerminationStatus status, int error_code,
    const CefString &error_string)
{
    queue_cef_ui_event(this, 6, std::string(), static_cast<gint>(status));
    renderer_unresponsive_.store(false);
    hang_callback_ = nullptr;
    (void)error_code;
    (void)error_string;
}

struct CefDownloadChoice {
    ClientWeb *owner;
    CefRefPtr<CefBeforeDownloadCallback> callback;
    std::string filename;
};

static void on_cef_download_dialog_response(GtkDialog *dialog, gint response,
                                             gpointer data)
{
    auto *callback = static_cast<CefRefPtr<CefBeforeDownloadCallback> *>(data);
    if (callback && *callback) {
        if (response == GTK_RESPONSE_ACCEPT) {
            gchar *path = gtk_file_chooser_get_filename(
                GTK_FILE_CHOOSER(dialog));
            if (path) {
                (*callback)->Continue(path, false);
                g_free(path);
            }
        }
    }
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static gboolean show_cef_download_dialog(gpointer data)
{
    std::unique_ptr<CefDownloadChoice> choice(
        static_cast<CefDownloadChoice *>(data));
    if (!choice->owner || choice->owner->closing ||
        !choice->callback) {
        return G_SOURCE_REMOVE;
    }
    gchar *downloads = g_build_filename(g_get_home_dir(), "Downloads", nullptr);
    g_mkdir_with_parents(downloads, 0700);
    GtkWindow *parent = choice->owner->window &&
        GTK_IS_WINDOW(choice->owner->window) ?
        GTK_WINDOW(choice->owner->window) : nullptr;
    GtkWidget *dialog = gtk_file_chooser_dialog_new(
        "Save Download", parent,
        GTK_FILE_CHOOSER_ACTION_SAVE, "_Cancel", GTK_RESPONSE_CANCEL,
        "_Save", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    if (parent)
        gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    gtk_file_chooser_set_do_overwrite_confirmation(
        GTK_FILE_CHOOSER(dialog), TRUE);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), downloads);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog),
                                     choice->filename.c_str());
    g_free(downloads);
    auto *callback = new CefRefPtr<CefBeforeDownloadCallback>(
        choice->callback);
    g_signal_connect(dialog, "response",
                     G_CALLBACK(on_cef_download_dialog_response), callback);
    g_object_set_data_full(
        G_OBJECT(dialog), "clientweb-cef-download-callback", callback,
        [](gpointer ptr) {
            delete static_cast<CefRefPtr<CefBeforeDownloadCallback> *>(ptr);
        });
    gtk_widget_show_all(dialog);
    gtk_window_present(GTK_WINDOW(dialog));
    return G_SOURCE_REMOVE;
}

bool ClientWebCefView::OnBeforeDownload(
    CefRefPtr<CefBrowser>, CefRefPtr<CefDownloadItem>,
    const CefString &suggested_name,
    CefRefPtr<CefBeforeDownloadCallback> callback)
{
    if (!owner_ || !callback) {
        return false;
    }
    auto *choice = new CefDownloadChoice{
        owner_, callback, suggested_name.ToString()};
    if (debug_enabled())
        debug_log("CEF download prompt tab=%u filename=%s",
                  owner_->tab_id, choice->filename.c_str());
    if (!g_idle_add_full(G_PRIORITY_DEFAULT, show_cef_download_dialog,
                         choice, nullptr)) {
        delete choice;
        error_log("ClientWeb: could not schedule the download dialog.");
    }
    return true;
}

struct CefDownloadStatus {
    ClientWeb *owner;
    std::string message;
};

static gboolean show_cef_download_status(gpointer data)
{
    std::unique_ptr<CefDownloadStatus> status(
        static_cast<CefDownloadStatus *>(data));
    if (status->owner && !status->owner->closing)
        set_download_status(status->owner, status->message.c_str());
    return G_SOURCE_REMOVE;
}

void ClientWebCefView::OnDownloadUpdated(
    CefRefPtr<CefBrowser>, CefRefPtr<CefDownloadItem> item,
    CefRefPtr<CefDownloadItemCallback>)
{
    if (!owner_ || !item)
        return;
    std::string message;
    if (item->IsComplete())
        message = "Download complete: " + item->GetFullPath().ToString();
    else if (item->IsCanceled())
        message = "Download canceled";
    else if (item->IsInProgress())
        message = "Downloading " + item->GetSuggestedFileName().ToString() +
            " (" + std::to_string(std::max(0, item->GetPercentComplete())) +
            "%)";
    if (!message.empty()) {
        auto *status = new CefDownloadStatus{owner_, message};
        if (!g_idle_add_full(G_PRIORITY_DEFAULT, show_cef_download_status,
                             status, nullptr))
            delete status;
    }
}

static std::string trim(const gchar *text)
{
    std::string value = text ? text : "";
    auto first = std::find_if_not(value.begin(), value.end(),
                                  [](unsigned char c) { return std::isspace(c); });
    auto last = std::find_if_not(value.rbegin(), value.rend(),
                                 [](unsigned char c) { return std::isspace(c); }).base();
    if (first >= last)
        return {};
    value = std::string(first, last);
    return value;
}

static std::string normalize_url(const gchar *input)
{
    std::string value = trim(input);
    if (value.empty())
        return {};

    if (std::any_of(value.begin(), value.end(),
                    [](unsigned char c) { return std::isspace(c); })) {
        gchar *escaped = g_uri_escape_string(value.c_str(), nullptr, FALSE);
        std::string query = "https://duckduckgo.com/?q=" + std::string(escaped);
        g_free(escaped);
        return query;
    }

    std::string lower = value;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    const bool local = lower == "localhost" || lower.rfind("localhost:", 0) == 0 ||
                       lower.rfind("localhost/", 0) == 0 ||
                       lower.rfind("127.0.0.1", 0) == 0 ||
                       lower.rfind("[::1]", 0) == 0;
    if (local && lower.find(':') == std::string::npos)
        value = "http://" + value;
    else if (local && lower.find("://") == std::string::npos)
        value = "http://" + value;
    else if (value.find("://") == std::string::npos &&
             value.rfind("about:", 0) != 0)
        value = "https://" + value;

    GError *error = nullptr;
    GUri *uri = g_uri_parse(value.c_str(), G_URI_FLAGS_NONE, &error);
    if (!uri) {
        g_clear_error(&error);
        return {};
    }
    const gchar *scheme = g_uri_get_scheme(uri);
    const gchar *host = g_uri_get_host(uri);
    const bool valid_scheme = scheme &&
        (g_ascii_strcasecmp(scheme, "http") == 0 ||
         g_ascii_strcasecmp(scheme, "https") == 0 ||
         g_ascii_strcasecmp(scheme, "ftp") == 0 ||
         g_ascii_strcasecmp(scheme, "file") == 0 ||
         g_ascii_strcasecmp(scheme, "about") == 0);
    const bool valid_host = scheme &&
        (g_ascii_strcasecmp(scheme, "file") == 0 ||
         g_ascii_strcasecmp(scheme, "about") == 0 || (host && *host));
    g_uri_unref(uri);
    return valid_scheme && valid_host ? value : std::string();
}

static void show_browser(ClientWeb *app)
{
    if (!gtk_widget_get_visible(app->browser_page)) {
        gtk_widget_show(app->browser_page);
        app->split_resize_attempts = 0;
        if (!app->split_source_id)
            app->split_source_id = g_timeout_add(
                20, +[](gpointer data) -> gboolean {
                    auto *tab = static_cast<ClientWeb *>(data);
                    if (!tab || tab->closing) {
                        if (tab)
                            tab->split_source_id = 0;
                        return G_SOURCE_REMOVE;
                    }
                    if (!gtk_widget_get_realized(tab->terminal) ||
                        gtk_widget_get_allocated_height(tab->split) <= 0) {
                        if (++tab->split_resize_attempts < 25)
                            return G_SOURCE_CONTINUE;
                        tab->split_source_id = 0;
                        return G_SOURCE_REMOVE;
                    }
                    glong row_height = vte_terminal_get_char_height(
                        VTE_TERMINAL(tab->terminal));
                    if (row_height <= 0)
                        row_height = 18;
                    const gint terminal_height =
                        static_cast<gint>(row_height * 3);
                    gtk_widget_set_size_request(
                        tab->terminal, -1, terminal_height);
                    gint status_height = 0;
                    for (GtkWidget *status : {
                             tab->download_status,
                             tab->page_address_status}) {
                        if (status && gtk_widget_get_visible(status)) {
                            gint minimum = 0;
                            gint natural = 0;
                            gtk_widget_get_preferred_height(
                                status, &minimum, &natural);
                            status_height += natural;
                        }
                    }
                    gtk_paned_set_position(GTK_PANED(tab->split),
                                           terminal_height + status_height);
                    tab->split_source_id = 0;
                    return G_SOURCE_REMOVE;
                }, app);
    }
    if (app->page_address_status &&
        *gtk_label_get_text(GTK_LABEL(app->page_address_status)))
        gtk_widget_show(app->page_address_status);
}

static void install_video_arrow_seek_script(WebKitApi *webkit, GtkWidget *view)
{
    if (!webkit || !view || !webkit->web_view_get_user_content_manager ||
        !webkit->user_script_new || !webkit->user_content_manager_add_script ||
        !webkit->user_script_unref)
        return;
    GObject *manager = G_OBJECT(
        webkit->web_view_get_user_content_manager(view));
    if (!manager ||
        g_object_get_data(manager, "clientweb-video-arrow-seek-installed"))
        return;
    static const gchar script[] = R"JS(
(() => {
  let hoveredVideo = null;
  const findVideo = (node) => {
    while (node && node !== document) {
      if (node instanceof HTMLVideoElement) return node;
      node = node.parentNode || node.host || null;
    }
    return null;
  };
  document.addEventListener("pointerover", (event) => {
    const video = findVideo(event.target);
    if (video) hoveredVideo = video;
  }, true);
  document.addEventListener("focusin", (event) => {
    const video = findVideo(event.target);
    if (video) hoveredVideo = video;
  }, true);
  document.addEventListener("keydown", (event) => {
    if (event.key !== "ArrowLeft" && event.key !== "ArrowRight") return;
    const active = document.activeElement;
    if (active && (active.isContentEditable ||
        /^(INPUT|TEXTAREA|SELECT)$/.test(active.tagName))) return;
    const pageFocused = !active || active === document.body ||
                        active === document.documentElement;
    const video = findVideo(active) || (pageFocused && hoveredVideo &&
        hoveredVideo.isConnected ? hoveredVideo : null);
    if (!video || !Number.isFinite(video.duration)) return;
    event.preventDefault();
    event.stopPropagation();
    const delta = event.key === "ArrowRight" ? 5 : -5;
    video.currentTime = Math.max(0, Math.min(video.duration,
                                             video.currentTime + delta));
  }, true);
})();
)JS";
    void *user_script = webkit->user_script_new(script, 0, 0, nullptr, nullptr);
    if (!user_script)
        return;
    webkit->user_content_manager_add_script(manager, user_script);
    webkit->user_script_unref(user_script);
    g_object_set_data(manager, "clientweb-video-arrow-seek-installed",
                      GINT_TO_POINTER(1));
}

static void connect_web_view_signals(ClientWeb *app)
{
    if (ClientWebCefView *state = cef_view_state(app->web_view))
        state->SetOwner(app);
    install_video_arrow_seek_script(app->webkit, app->web_view);
    if (app->webkit->web_view_get_settings) {
        GObject *settings = G_OBJECT(
            app->webkit->web_view_get_settings(app->web_view));
        if (settings)
            g_object_set(settings,
                         "javascript-can-open-windows-automatically",
                         FALSE, nullptr);
    }
    connect_download_context(app);
    gtk_widget_set_can_focus(app->web_view, TRUE);
    gtk_widget_add_events(app->web_view,
                         GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                         GDK_KEY_PRESS_MASK | GDK_KEY_RELEASE_MASK |
                         GDK_POINTER_MOTION_MASK | GDK_SCROLL_MASK |
                         GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(app->web_view, "key-press-event",
                     G_CALLBACK(on_web_view_key_press), app);
    g_signal_connect(app->web_view, "key-release-event",
                     G_CALLBACK(on_web_view_key_release), app);
    g_signal_connect(app->web_view, "button-press-event",
                     G_CALLBACK(on_web_button_press), app);
    g_signal_connect(app->web_view, "button-release-event",
                     G_CALLBACK(on_web_button_release), app);
    g_signal_connect(app->web_view, "motion-notify-event",
                     G_CALLBACK(on_web_motion), app);
    g_signal_connect(app->web_view, "enter-notify-event",
                     G_CALLBACK(on_web_enter), app);
    g_signal_connect(app->web_view, "leave-notify-event",
                     G_CALLBACK(on_web_leave), app);
    g_signal_connect(app->web_view, "scroll-event",
                     G_CALLBACK(on_web_scroll), app);
    g_signal_connect(app->web_view, "focus-in-event",
                     G_CALLBACK(on_web_focus_change), app);
    g_signal_connect(app->web_view, "focus-out-event",
                     G_CALLBACK(on_web_focus_change), app);
    g_signal_connect(app->web_view, "size-allocate",
                     G_CALLBACK(on_web_size_allocate), app);
    g_signal_connect(app->web_view, "draw", G_CALLBACK(on_web_draw), app);
}

static bool set_web_view_mode(ClientWeb *app, bool private_mode)
{
    private_mode = private_mode || app->private_window ||
                   app->private_mode_persistent;
    if (app->private_mode == private_mode)
        return true;

    BrowserSubtab *subtab = find_browser_subtab(app, app->web_view);
    if (!subtab)
        return false;

    std::string uri;
    if (private_mode) {
        uri = subtab->requested_uri;
        const gchar *current_uri = app->webkit->get_uri(app->web_view);
        if (current_uri && *current_uri)
            uri = current_uri;
    }

    GtkWidget *replacement = nullptr;
    if (private_mode) {
        void *context = private_context_for(app->owner);
        if (!context)
            return false;
        replacement = app->webkit->new_view_with_context(context);
    } else {
        replacement = app->webkit->new_view();
    }
    if (!replacement)
        return false;

    if (app->web_view)
        gtk_container_remove(GTK_CONTAINER(subtab->page), app->web_view);
    app->web_view = replacement;
    app->private_mode = private_mode;
    subtab->web_view = replacement;
    subtab->private_mode = private_mode;
    gtk_widget_set_hexpand(app->web_view, TRUE);
    gtk_widget_set_vexpand(app->web_view, TRUE);
    gtk_container_add(GTK_CONTAINER(subtab->page), app->web_view);
    set_terminal_private_palette(app,
                                 private_mode || app->private_mode_persistent);
    connect_web_view_signals(app);
    gtk_widget_show(app->web_view);
    subtab->requested_uri = uri;
    subtab->navigation_failed = false;
    if (!uri.empty())
        app->webkit->load_uri(app->web_view, uri.c_str());
    return true;
}

static void set_terminal_private_palette(ClientWeb *app, bool private_mode)
{
    if (!app || !app->terminal ||
        (app->terminal_palette_initialized &&
         app->private_palette_active == private_mode))
        return;
    GdkRGBA foreground;
    GdkRGBA background;
    gdk_rgba_parse(&foreground, "#f8e45c");
    gdk_rgba_parse(&background, "#15811c");
    if (private_mode) {
        constexpr const char *colors[] = {
            "#000000", "#cc0000", "#ff69b4", "#c4a000",
            "#3465a4", "#75507b", "#06989a", "#d3d7cf",
            "#555753", "#ef2929", "#ff69b4", "#fce94f",
            "#729fcf", "#ad7fa8", "#34e2e2", "#eeeeec"
        };
        GdkRGBA palette[G_N_ELEMENTS(colors)];
        for (gsize i = 0; i < G_N_ELEMENTS(colors); ++i)
            gdk_rgba_parse(&palette[i], colors[i]);
        vte_terminal_set_colors(VTE_TERMINAL(app->terminal), &foreground,
                                &background, palette, G_N_ELEMENTS(palette));
    } else {
        vte_terminal_set_colors(VTE_TERMINAL(app->terminal), &foreground,
                                &background, nullptr, 0);
    }
    app->private_palette_active = private_mode;
    app->terminal_palette_initialized = true;
}

static bool set_private_mode(ClientWeb *app, bool enabled, bool persistent)
{
    if (app->private_window && !enabled)
        return false;
    app->private_mode_persistent = enabled && persistent;
    BrowserSubtab *active = find_browser_subtab(app, app->web_view);
    if (!active)
        return false;
    bool changed = false;
    for (BrowserSubtab *subtab : app->browser_tabs) {
        if (subtab->private_mode == enabled)
            continue;
        app->web_view = subtab->web_view;
        app->private_mode = subtab->private_mode;
        if (!set_web_view_mode(app, enabled)) {
            app->web_view = active->web_view;
            app->private_mode = active->private_mode;
            return false;
        }
        changed = true;
    }
    app->web_view = active->web_view;
    app->private_mode = active->private_mode;
    set_terminal_private_palette(app,
                                 enabled || app->private_mode_persistent);
    if (changed) {
        app->private_mode = enabled;
        app->requested_uri = active->requested_uri;
        gtk_entry_set_text(GTK_ENTRY(app->address),
                           active->requested_uri.c_str());
        if (active->requested_uri.empty()) {
            if (app->page_address_status) {
                gtk_label_set_text(GTK_LABEL(app->page_address_status), "");
                gtk_widget_hide(app->page_address_status);
            }
        } else {
            update_page_address_status(app, active->requested_uri.c_str());
        }
        on_title_changed(G_OBJECT(active->web_view), nullptr, app);
    }
    if (!enabled && !owner_has_private_views(app->owner))
        release_private_context(app->owner);
    return true;
}

static void load_address(ClientWeb *app, bool private_mode = false)
{
    std::string uri = normalize_url(gtk_entry_get_text(GTK_ENTRY(app->address)));
    if (uri.empty()) {
        error_log("ClientWeb: enter a valid http, https, ftp, or local file address.");
        return;
    }
    if (!set_web_view_mode(app, private_mode)) {
        error_log("ClientWeb: could not create the requested web context.");
        return;
    }
    app->requested_uri = uri;
    if (BrowserSubtab *subtab = find_browser_subtab(app, app->web_view)) {
        subtab->requested_uri = uri;
        subtab->navigation_failed = false;
    }
    gtk_entry_set_text(GTK_ENTRY(app->address), uri.c_str());
    show_browser(app);
    gtk_widget_hide(app->address);
    app->address_visible = false;
    app->webkit->load_uri(app->web_view, uri.c_str());
    gtk_widget_grab_focus(app->web_view);
}

static void on_address_activate(GtkEntry *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    load_address(app, app->private_mode || app->private_mode_persistent);
}

static void append_website_history(const gchar *uri, bool private_mode)
{
    if (private_mode || !uri ||
        !(g_str_has_prefix(uri, "http://") ||
          g_str_has_prefix(uri, "https://") ||
          g_str_has_prefix(uri, "ftp://")))
        return;

    std::string line(uri);
    if (line.find_first_of("\r\n\t") != std::string::npos)
        return;
    line.push_back('\n');
    gchar *directory = g_build_filename(g_get_user_data_dir(), "clientweb", nullptr);
    if (g_mkdir_with_parents(directory, 0700) != 0) {
        g_free(directory);
        return;
    }
    gchar *path = g_build_filename(directory, "history.txt", nullptr);
    int fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd >= 0) {
        size_t written = 0;
        while (written < line.size()) {
            ssize_t amount = write(fd, line.data() + written, line.size() - written);
            if (amount <= 0)
                break;
            written += static_cast<size_t>(amount);
        }
        close(fd);
        g_chmod(path, 0600);
    }
    g_free(path);
    g_free(directory);
}

static void update_page_address_status(ClientWeb *app, const gchar *uri)
{
    if (!app || !app->page_address_status || !uri || !*uri)
        return;

    constexpr char hex[] = "0123456789ABCDEF";
    std::string safe_uri;
    for (const unsigned char byte : std::string(uri)) {
        if (byte < 0x20 || byte == 0x7f) {
            safe_uri.push_back('%');
            safe_uri.push_back(hex[byte >> 4]);
            safe_uri.push_back(hex[byte & 0x0f]);
        } else {
            safe_uri.push_back(static_cast<char>(byte));
        }
    }

    const std::string label = "Current page: " + safe_uri;
    gtk_label_set_text(GTK_LABEL(app->page_address_status), label.c_str());
    gtk_widget_set_tooltip_text(app->page_address_status, label.c_str());
    if (gtk_widget_get_visible(app->browser_page))
        gtk_widget_show(app->page_address_status);
}

static void on_load_changed(GtkWidget *view, gint event, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    BrowserSubtab *subtab = find_browser_subtab(app, view);
    if (!subtab)
        return;
    if (debug_enabled()) {
        const std::string origin = diagnostic_origin(
            app->webkit->get_uri(view), subtab->private_mode);
        debug_log("load event=%d tab=%u origin=%s active=%d auto-used=%d "
                  "recovery-pending=%d",
                  event, app->tab_id, origin.c_str(), view == app->web_view,
                  subtab->automatic_recovery_used,
                  subtab->automatic_recovery_reload_pending);
    }
    if (event == 0) {
        if (subtab->unresponsive_recovery_source_id) {
            g_source_remove(subtab->unresponsive_recovery_source_id);
            subtab->unresponsive_recovery_source_id = 0;
        }
        if (subtab->automatic_recovery_reload_pending)
            subtab->automatic_recovery_reload_pending = false;
        else
            subtab->automatic_recovery_used = false;
        subtab->navigation_failed = false;
        if (view == app->web_view) {
            app->navigation_failed = false;
            app->web_process_unresponsive = false;
            if (app->download_status) {
                const gchar *status =
                    gtk_label_get_text(GTK_LABEL(app->download_status));
                if (g_strcmp0(status,
                              "Web content stopped; press F5 to reload.") == 0 ||
                    g_strcmp0(status,
                              "Web page is unresponsive; restarting shortly (F5 to retry).") == 0)
                    gtk_widget_hide(app->download_status);
            }
        }
    }
    if (event == 2)
        apply_website_zoom(app->webkit, view, app->webkit->get_uri(view));
    const gchar *uri = app->webkit->get_uri(view);
    if (uri && *uri && event == 3 && !subtab->navigation_failed) {
        subtab->requested_uri = uri;
        if (view == app->web_view) {
            app->navigation_failed = false;
            app->requested_uri = uri;
            gtk_entry_set_text(GTK_ENTRY(app->address), uri);
            update_page_address_status(app, uri);
        }
        append_website_history(uri, subtab->private_mode);
    }
    (void)event;
}

static gboolean on_load_failed(GtkWidget *view, gint, const gchar *,
                               GError *error, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    BrowserSubtab *subtab = find_browser_subtab(app, view);
    if (subtab) {
        subtab->navigation_failed = true;
        if (view == app->web_view)
            app->navigation_failed = true;
    }
    const gchar *domain = error ? g_quark_to_string(error->domain) : "unknown";
    const std::string origin = diagnostic_origin(
        app->webkit->get_uri(view), subtab && subtab->private_mode);
    error_log("page load failed tab=%u origin=%s domain=%s code=%d",
              app->tab_id, origin.c_str(), domain ? domain : "unknown",
              error ? error->code : 0);
    return FALSE;
}

static void on_web_process_terminated(GtkWidget *view, gint reason,
                                     gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    BrowserSubtab *subtab = find_browser_subtab(app, view);
    const bool reload_after_termination = subtab &&
        subtab->reload_after_process_termination;
    if (subtab) {
        subtab->reload_after_process_termination = false;
        if (subtab->unresponsive_recovery_source_id) {
            g_source_remove(subtab->unresponsive_recovery_source_id);
            subtab->unresponsive_recovery_source_id = 0;
        }
    }
    const std::string origin = diagnostic_origin(
        app->webkit->get_uri(view), subtab && subtab->private_mode);
    if (reason == 2) {
        debug_log("WebKit process terminated tab=%u origin=%s reason=%d "
                  "(%s) auto-reload=%d",
                  app->tab_id, origin.c_str(), reason,
                  webkit_termination_reason_name(reason),
                  reload_after_termination);
    } else {
        error_log("WebKit process terminated tab=%u origin=%s reason=%d "
                  "(%s) auto-reload=%d",
                  app->tab_id, origin.c_str(), reason,
                  webkit_termination_reason_name(reason),
                  reload_after_termination);
    }
    if (app->web_view == view) {
        app->web_process_unresponsive = false;
        set_download_status(app, "Web content stopped; press F5 to reload.");
    }
    if (reload_after_termination) {
        if (debug_enabled())
            debug_log("ClientWeb debug: reloading after terminating unresponsive content");
        app->webkit->reload(view);
    }
}

static void reload_web_view(ClientWeb *app, GtkWidget *view,
                            const gchar *trigger)
{
    if (!app || !view || app->closing)
        return;

    BrowserSubtab *subtab = find_browser_subtab(app, view);
    if (subtab && subtab->unresponsive_recovery_source_id) {
        g_source_remove(subtab->unresponsive_recovery_source_id);
        subtab->unresponsive_recovery_source_id = 0;
    }

    if (subtab) {
        if (ClientWebCefView *state = cef_view_state(view);
            state && state->RendererUnresponsive()) {
            subtab->reload_after_process_termination = true;
            state->TerminateRenderer();
            return;
        }
    }

    gboolean responsive = TRUE;
    const bool has_responsiveness_property = g_object_class_find_property(
        G_OBJECT_GET_CLASS(view), "is-web-process-responsive") != nullptr;
    if (has_responsiveness_property)
        g_object_get(view, "is-web-process-responsive",
                     &responsive, nullptr);

    if (debug_enabled()) {
        const std::string origin = diagnostic_origin(
            app->webkit->get_uri(view), subtab && subtab->private_mode);
        debug_log("reload request trigger=%s tab=%u origin=%s responsive=%d "
                  "terminate-api=%d auto-used=%d",
                  trigger ? trigger : "unspecified", app->tab_id,
                  origin.c_str(), responsive,
                  app->webkit->terminate_web_process != nullptr,
                  subtab ? subtab->automatic_recovery_used : 0);
    }
    if (!responsive && app->webkit->terminate_web_process && subtab) {
        subtab->reload_after_process_termination = true;
        if (debug_enabled())
            debug_log("ClientWeb debug: forcing unresponsive WebKit process to terminate");
        app->webkit->terminate_web_process(view);
        return;
    }

    if (debug_enabled())
        debug_log("ClientWeb debug: requesting WebKit reload");
    app->webkit->reload(view);
}

static gboolean auto_recover_unresponsive_web_view(gpointer data)
{
    auto *subtab = static_cast<BrowserSubtab *>(data);
    if (!subtab)
        return G_SOURCE_REMOVE;
    subtab->unresponsive_recovery_source_id = 0;
    ClientWeb *app = subtab->owner;
    if (!app || app->closing || !subtab->web_view)
        return G_SOURCE_REMOVE;
    if (subtab->web_view != app->web_view) {
        if (debug_enabled())
            debug_log("cancelled background-view auto-recovery tab=%u",
                      app->tab_id);
        return G_SOURCE_REMOVE;
    }

    gboolean responsive = TRUE;
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(subtab->web_view),
                                     "is-web-process-responsive"))
        g_object_get(subtab->web_view, "is-web-process-responsive",
                     &responsive, nullptr);
    if (responsive)
        return G_SOURCE_REMOVE;

    if (subtab->automatic_recovery_used)
        return G_SOURCE_REMOVE;
    subtab->automatic_recovery_used = true;
    subtab->automatic_recovery_reload_pending = true;
    if (debug_enabled())
        debug_log("ClientWeb debug: automatically recovering unresponsive tab %u",
                  app->tab_id);
    reload_web_view(app, subtab->web_view, "automatic-recovery");
    return G_SOURCE_REMOVE;
}

static void on_web_process_responsiveness_changed(GObject *object,
                                                  GParamSpec *,
                                                  gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (!app)
        return;
    GtkWidget *view = GTK_WIDGET(object);
    BrowserSubtab *subtab = find_browser_subtab(app, view);
    if (!subtab)
        return;
    gboolean responsive = TRUE;
    g_object_get(object, "is-web-process-responsive", &responsive, nullptr);
    const std::string origin = diagnostic_origin(
        app->webkit->get_uri(view), subtab->private_mode);
    constexpr const char *warning =
        "Web page is unresponsive; restarting shortly (F5 to retry).";
    if (debug_enabled())
        debug_log("responsiveness tab=%u origin=%s responsive=%d active=%d "
                  "auto-used=%d timer=%u",
                  app->tab_id, origin.c_str(), responsive,
                  view == app->web_view, subtab->automatic_recovery_used,
                  subtab->unresponsive_recovery_source_id);
    if (!responsive) {
        if (view == app->web_view && !app->web_process_unresponsive)
            error_log("ClientWeb: WebKit content became unresponsive in tab %u.",
                      app->tab_id);
        if (view == app->web_view) {
            app->web_process_unresponsive = true;
            set_download_status(app, warning);
        }
        if (view == app->web_view &&
            !subtab->automatic_recovery_used &&
            !subtab->unresponsive_recovery_source_id) {
            subtab->unresponsive_recovery_source_id =
                g_timeout_add_seconds(3, auto_recover_unresponsive_web_view,
                                      subtab);
            if (!subtab->unresponsive_recovery_source_id)
                error_log("could not schedule automatic recovery for tab=%u",
                          app->tab_id);
            else if (debug_enabled())
                debug_log("scheduled automatic recovery tab=%u source=%u delay=3s",
                          app->tab_id,
                          subtab->unresponsive_recovery_source_id);
        }
    } else {
        if (subtab->unresponsive_recovery_source_id) {
            g_source_remove(subtab->unresponsive_recovery_source_id);
            subtab->unresponsive_recovery_source_id = 0;
        }
    }
    if (responsive && view == app->web_view &&
        app->web_process_unresponsive) {
        app->web_process_unresponsive = false;
        if (app->download_status &&
            g_strcmp0(gtk_label_get_text(GTK_LABEL(app->download_status)),
                      warning) == 0)
            gtk_widget_hide(app->download_status);
    }
}

static void set_download_status(ClientWeb *app, const std::string &message)
{
    if (!app || app->closing || !app->download_status)
        return;
    gtk_label_set_text(GTK_LABEL(app->download_status), message.c_str());
    gtk_widget_show(app->download_status);
}

static gchar *sanitize_download_name(const gchar *name)
{
    gchar *valid = g_utf8_make_valid(name && *name ? name : "download", -1);
    std::string safe;
    for (const gchar *cursor = valid; *cursor;) {
        const gunichar character = g_utf8_get_char(cursor);
        if (g_unichar_iscntrl(character) || character == '/' ||
            character == '\\' || character == 0x2028 || character == 0x2029) {
            safe.push_back('_');
        } else {
            const gchar *next = g_utf8_next_char(cursor);
            safe.append(cursor, static_cast<size_t>(next - cursor));
        }
        cursor = g_utf8_next_char(cursor);
    }
    g_free(valid);
    return g_strdup(safe.empty() ? "download" : safe.c_str());
}

static gchar *make_unique_download_path(const gchar *directory,
                                       const gchar *suggested_filename,
                                       gchar **display_name)
{
    const gchar *suggested = suggested_filename && *suggested_filename ?
                             suggested_filename : "download";
    GError *error = nullptr;
    gchar *native_name = g_filename_from_utf8(suggested, -1, nullptr, nullptr,
                                              &error);
    if (!native_name) {
        g_clear_error(&error);
        native_name = g_strdup("download");
    }

    gchar *base = g_path_get_basename(native_name);
    g_free(native_name);
    if (!base || !*base || g_str_equal(base, ".") || g_str_equal(base, "..")) {
        g_free(base);
        base = g_strdup("download");
    }
    gchar *utf8_base = g_filename_to_utf8(base, -1, nullptr, nullptr, &error);
    if (utf8_base) {
        gchar *safe_base = sanitize_download_name(utf8_base);
        gchar *safe_native_base =
            g_filename_from_utf8(safe_base, -1, nullptr, nullptr, &error);
        g_free(utf8_base);
        g_free(safe_base);
        if (safe_native_base) {
            g_free(base);
            base = safe_native_base;
        } else {
            g_clear_error(&error);
        }
    } else {
        g_clear_error(&error);
    }

    const gchar *dot = std::strrchr(base, '.');
    const bool has_extension = dot && dot != base;
    gchar *stem = has_extension ?
        g_strndup(base, static_cast<gsize>(dot - base)) : g_strdup(base);
    const gchar *extension = has_extension ? dot : "";
    gchar *path = nullptr;
    gchar *chosen_name = nullptr;

    for (guint index = 0; index < 100000; ++index) {
        g_free(chosen_name);
        chosen_name = index == 0 ?
            g_strdup(base) :
            g_strdup_printf("%s (%u)%s", stem, index, extension);
        g_free(path);
        path = g_build_filename(directory, chosen_name, nullptr);
        struct stat file_stat {};
        if (g_lstat(path, &file_stat) != 0 && errno == ENOENT)
            break;
        g_clear_pointer(&path, g_free);
    }

    g_free(stem);
    g_free(base);
    if (!path) {
        g_free(chosen_name);
        return nullptr;
    }

    gchar *utf8_name = g_filename_to_utf8(chosen_name, -1, nullptr, nullptr,
                                          &error);
    if (!utf8_name) {
        g_clear_error(&error);
        utf8_name = g_strdup("download");
    }
    *display_name = sanitize_download_name(utf8_name);
    g_free(utf8_name);
    g_free(chosen_name);
    return path;
}

static ClientWeb *find_tab_for_download(ClientWebWindow *owner, GtkWidget *view)
{
    for (ClientWeb *tab : owner->tabs) {
        if (find_browser_subtab(tab, view))
            return tab;
    }

    const gint current =
        gtk_notebook_get_current_page(GTK_NOTEBOOK(owner->notebook));
    if (current < 0)
        return nullptr;
    GtkWidget *page =
        gtk_notebook_get_nth_page(GTK_NOTEBOOK(owner->notebook), current);
    for (ClientWeb *tab : owner->tabs) {
        if (tab->page == page)
            return tab;
    }
    return nullptr;
}

static void remove_download_from_tab(DownloadInfo *info)
{
    if (!info || !info->app)
        return;
    ClientWeb *app = info->app;
    auto &downloads = app->downloads;
    downloads.erase(std::remove(downloads.begin(), downloads.end(), info),
                    downloads.end());
    info->app = nullptr;
}

static void destroy_download_info(gpointer data)
{
    delete static_cast<DownloadInfo *>(data);
}

static gboolean on_download_decide_destination(GObject *object,
                                                const gchar *suggested_filename,
                                                gpointer data)
{
    auto *download = object;
    auto *info = static_cast<DownloadInfo *>(data);
    if (!info || !info->webkit)
        return TRUE;
    ClientWeb *app = info ? info->app : nullptr;
    gchar *directory = g_build_filename(g_get_home_dir(), "Downloads", nullptr);
    if (g_mkdir_with_parents(directory, 0755) != 0 ||
        !g_file_test(directory, G_FILE_TEST_IS_DIR)) {
        set_download_status(app, "Download failed: cannot create ~/Downloads");
        error_log("ClientWeb: could not create the Downloads directory.");
        info->webkit->download_cancel(download);
        g_free(directory);
        return TRUE;
    }

    gchar *display_name = nullptr;
    gchar *path = make_unique_download_path(directory, suggested_filename,
                                            &display_name);
    GError *error = nullptr;
    gchar *destination = path ?
        g_filename_to_uri(path, nullptr, &error) : nullptr;
    if (!destination) {
        set_download_status(app, "Download failed: could not choose a filename");
        error_log("ClientWeb: could not select a download destination.");
        info->webkit->download_cancel(download);
        g_clear_error(&error);
        g_free(display_name);
        g_free(path);
        g_free(directory);
        return TRUE;
    }

    info->filename = display_name ? display_name : "download";
    info->destination_path = path ? path : "";
    if (app)
        set_download_status(app, "Downloading to ~/Downloads/" +
                            info->filename + ": 0%");
    info->webkit->download_set_allow_overwrite(download, FALSE);
    info->webkit->download_set_destination(download, destination);
    if (debug_enabled())
        debug_log("ClientWeb debug: tab %u download destination selected",
                  app ? app->tab_id : 0);

    g_free(destination);
    g_free(path);
    g_free(display_name);
    g_free(directory);
    return TRUE;
}

static void on_download_progress_changed(GObject *object, GParamSpec *,
                                         gpointer data)
{
    auto *info = static_cast<DownloadInfo *>(data);
    if (!info || !info->app || info->app->closing)
        return;

    if (info->expected_size == 0 && info->webkit->download_get_response &&
        info->webkit->uri_response_get_content_length) {
        void *response = info->webkit->download_get_response(object);
        if (response)
            info->expected_size =
                info->webkit->uri_response_get_content_length(response);
    }
    gdouble progress =
        info->webkit->download_get_estimated_progress(object);
    if (!std::isfinite(progress))
        progress = 0.0;
    progress = std::clamp(progress, 0.0, 1.0);
    guint percent = static_cast<guint>(progress * 100.0 + 0.5);
    if (info->expected_size == 0)
        percent = std::min(percent, 99u);
    const guint bucket = percent / 10;
    if (debug_enabled() && info->debug_progress_bucket != bucket) {
        debug_log("ClientWeb debug: tab %u download progress %u%%",
                  info->app->tab_id, percent);
        info->debug_progress_bucket = bucket;
    }
    set_download_status(info->app,
        "Downloading to ~/Downloads/" + info->filename + ": " +
        std::to_string(percent) + "%");
}

static void on_download_finished(GObject *object, gpointer data)
{
    auto *info = static_cast<DownloadInfo *>(data);
    if (!info || !info->app)
        return;
    if (info->expected_size == 0 && info->webkit->download_get_response &&
        info->webkit->uri_response_get_content_length) {
        void *response = info->webkit->download_get_response(object);
        if (response)
            info->expected_size =
                info->webkit->uri_response_get_content_length(response);
    }
    if (info->expected_size == 0) {
        set_download_status(info->app,
            "Download status unverified: ~/Downloads/" + info->filename +
            " (server size unavailable)");
        if (debug_enabled())
            debug_log("ClientWeb debug: tab %u download ended with unknown status",
                      info->app->tab_id);
    } else {
        set_download_status(info->app,
            "Downloaded ~/Downloads/" + info->filename + " (100%)");
        if (debug_enabled())
            debug_log("ClientWeb debug: tab %u download finished",
                      info->app->tab_id);
    }
    remove_download_from_tab(info);
}

static bool download_file_matches_response_size(const DownloadInfo *info)
{
    if (!info || info->destination_path.empty() || info->expected_size == 0)
        return false;
    struct stat file_info = {};
    if (stat(info->destination_path.c_str(), &file_info) != 0 ||
        !S_ISREG(file_info.st_mode) || file_info.st_size < 0)
        return false;
    return static_cast<guint64>(file_info.st_size) == info->expected_size;
}

static void on_download_failed(GObject *object, GError *error, gpointer data)
{
    auto *info = static_cast<DownloadInfo *>(data);
    if (!info || !info->app)
        return;
    if (info->expected_size == 0 && info->webkit->download_get_response &&
        info->webkit->uri_response_get_content_length) {
        void *response = info->webkit->download_get_response(object);
        if (response)
            info->expected_size =
                info->webkit->uri_response_get_content_length(response);
    }
    if (download_file_matches_response_size(info)) {
        set_download_status(info->app,
            "Downloaded ~/Downloads/" + info->filename + " (100%)");
        if (debug_enabled())
            debug_log("ClientWeb debug: tab %u WebKit reported failure after exact-size file",
                      info->app->tab_id);
        remove_download_from_tab(info);
        return;
    }

    if (info->expected_size == 0) {
        set_download_status(info->app,
            "Download status unverified: ~/Downloads/" + info->filename +
            " (server size unavailable)");
        const gchar *domain = error ? g_quark_to_string(error->domain) : "unknown";
        error_log("ClientWeb: download status unverified in tab %u (%s, code %d).",
                  info->app->tab_id, domain ? domain : "unknown",
                  error ? error->code : 0);
        remove_download_from_tab(info);
        return;
    }

    const gdouble progress =
        info->webkit->download_get_estimated_progress(object);
    const guint percent = std::isfinite(progress) ?
        static_cast<guint>(std::clamp(progress, 0.0, 1.0) * 100.0 + 0.5) : 0;
    const gchar *domain = error ? g_quark_to_string(error->domain) : "unknown";
    set_download_status(info->app, "Download failed: " + info->filename);
    error_log("ClientWeb: download failed in tab %u at %u%% (%s, code %d).",
              info->app->tab_id, percent, domain ? domain : "unknown",
              error ? error->code : 0);
    remove_download_from_tab(info);
}

static void on_web_context_download_started(GObject *, GObject *download,
                                            gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    if (!owner || owner->closing)
        return;
    if (g_object_get_data(download, "clientweb-download-info"))
        return;

    GtkWidget *view = owner->webkit->download_get_web_view(download);
    ClientWeb *app = find_tab_for_download(owner, view);
    if (debug_enabled())
        debug_log("ClientWeb debug: tab %u download started",
                  app ? app->tab_id : 0);
    auto *info = new DownloadInfo;
    info->app = app;
    info->webkit = owner->webkit;
    if (info->webkit->download_get_response &&
        info->webkit->uri_response_get_content_length) {
        void *response = info->webkit->download_get_response(download);
        if (response)
            info->expected_size =
                info->webkit->uri_response_get_content_length(response);
    }
    g_object_set_data_full(download, "clientweb-download-info", info,
                           destroy_download_info);
    if (app) {
        app->downloads.push_back(info);
        set_download_status(app, "Starting download to ~/Downloads...");
    }
    g_signal_connect(download, "decide-destination",
                     G_CALLBACK(on_download_decide_destination), info);
    g_signal_connect(download, "notify::estimated-progress",
                     G_CALLBACK(on_download_progress_changed), info);
    g_signal_connect(download, "finished", G_CALLBACK(on_download_finished),
                     info);
    g_signal_connect(download, "failed", G_CALLBACK(on_download_failed), info);
}

static void connect_download_context(ClientWeb *app)
{
    if (!app || !app->web_view || !app->webkit->web_view_get_context)
        return;
    GObject *context =
        G_OBJECT(app->webkit->web_view_get_context(app->web_view));
    if (!context ||
        g_object_get_data(context, "clientweb-download-handler-connected"))
        return;
    if (!g_signal_lookup("download-started", G_OBJECT_TYPE(context))) {
        error_log("ClientWeb: WebKit download-started signal is unavailable.");
        return;
    }
    g_object_set_data(context, "clientweb-download-handler-connected",
                      GINT_TO_POINTER(1));
    g_signal_connect(context, "download-started",
                     G_CALLBACK(on_web_context_download_started), app->owner);
    debug_log("ClientWeb debug: tab %u download handler connected",
              app->tab_id);
}

static gboolean on_web_button_press(GtkWidget *widget, GdkEventButton *event,
                                    gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    gtk_widget_grab_focus(widget);
    if (ClientWebCefView *state = cef_view_state(widget))
        state->SendMouseButton(event, true);
    if (debug_enabled()) {
        ++app->debug_input_sequence;
        GtkAllocation allocation;
        gtk_widget_get_allocation(widget, &allocation);
        const gchar *hover = !app->debug_have_hover_target ? "unknown" :
            app->debug_hover_is_link ? "link" : "not-link";
        const gchar *device = event->device ?
            gdk_device_get_name(event->device) : "unknown";
        GtkWidget *grab = gtk_grab_get_current();
        debug_log("input seq=%u tab=%u button-press=%u x=%.0f y=%.0f "
                  "size=%dx%d hover=%s device=%s gtk-grab=%s",
                  app->debug_input_sequence, app->tab_id, event->button,
                  event->x, event->y, allocation.width, allocation.height,
                  hover, device, grab ? G_OBJECT_TYPE_NAME(grab) : "none");
    }
    return FALSE;
}

static gboolean on_web_button_release(GtkWidget *widget, GdkEventButton *event,
                                      gpointer data)
{
    if (ClientWebCefView *state = cef_view_state(widget))
        state->SendMouseButton(event, false);
    if (debug_enabled()) {
        auto *app = static_cast<ClientWeb *>(data);
        ++app->debug_input_sequence;
        GtkAllocation allocation;
        gtk_widget_get_allocation(widget, &allocation);
        const gchar *device = event->device ?
            gdk_device_get_name(event->device) : "unknown";
        debug_log("input seq=%u tab=%u button-release=%u x=%.0f y=%.0f "
                  "size=%dx%d device=%s",
                  app->debug_input_sequence, app->tab_id, event->button,
                  event->x, event->y, allocation.width, allocation.height,
                  device);
    }
    return FALSE;
}

static gboolean on_web_motion(GtkWidget *widget, GdkEventMotion *event,
                              gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (ClientWebCefView *state = cef_view_state(widget))
        state->SendMouseMove(event);
    app->debug_pointer_x = event->x;
    app->debug_pointer_y = event->y;
    app->debug_have_pointer_position = true;
    if (debug_enabled()) {
        const gint64 now = g_get_monotonic_time();
        if (now - app->debug_last_pointer_log_us >= 500000) {
            const gchar *device = event->device ?
                gdk_device_get_name(event->device) : "unknown";
            debug_log("pointer-motion tab=%u x=%.0f y=%.0f state=0x%x "
                      "device=%s",
                      app->tab_id, event->x, event->y, event->state, device);
            app->debug_last_pointer_log_us = now;
        }
    }
    return FALSE;
}

static gboolean on_web_enter(GtkWidget *widget, GdkEventCrossing *,
                             gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (GdkWindow *window = gtk_widget_get_window(widget))
        gdk_window_set_cursor(window, nullptr);
    if (debug_enabled() && app)
        debug_log("ClientWeb debug: tab %u pointer entered WebView", app->tab_id);
    return FALSE;
}

static gboolean on_web_leave(GtkWidget *widget, GdkEventCrossing *,
                             gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    GdkWindow *window = gtk_widget_get_window(widget);
    if (window)
        gdk_window_set_cursor(window, nullptr);
    if (app) {
        app->debug_have_hover_target = false;
        app->debug_hover_is_link = false;
    }
    return FALSE;
}

static gboolean on_web_scroll(GtkWidget *widget, GdkEventScroll *event,
                              gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    gtk_widget_grab_focus(widget);
    if (ClientWebCefView *state = cef_view_state(widget))
        state->SendScroll(event);
    if (debug_enabled() && app) {
        ++app->debug_scroll_events_since_log;
        const gint64 now = g_get_monotonic_time();
        if (!app->debug_last_scroll_log_us ||
            now - app->debug_last_scroll_log_us >= 500000) {
            const gchar *device = event->device ?
                gdk_device_get_name(event->device) : "unknown";
            debug_log("scroll-batch tab=%u count=%u direction=%d state=0x%x "
                      "device=%s",
                      app->tab_id, app->debug_scroll_events_since_log,
                      event->direction, event->state, device);
            app->debug_scroll_events_since_log = 0;
            app->debug_last_scroll_log_us = now;
        }
    }
    return FALSE;
}

static gboolean on_web_focus_change(GtkWidget *widget, GdkEventFocus *event,
                                    gpointer data)
{
    if (ClientWebCefView *state = cef_view_state(widget))
        state->SendFocus(event->in);
    if (debug_enabled()) {
        auto *app = static_cast<ClientWeb *>(data);
        debug_log("ClientWeb debug: tab %u WebView focus %s",
                  app->tab_id, event->in ? "in" : "out");
    }
    return FALSE;
}

static void on_web_mouse_target_changed(GtkWidget *, gpointer hit_test,
                                        guint modifiers, gpointer data)
{
    if (debug_enabled()) {
        auto *app = static_cast<ClientWeb *>(data);
        const gboolean is_link = hit_test &&
            app->webkit->hit_test_context_is_link(hit_test);
        app->debug_have_hover_target = true;
        app->debug_hover_is_link = is_link;
        if (app->debug_have_pointer_position)
            debug_log("ClientWeb debug: tab %u hover target link=%d at %.0f,%.0f modifiers=0x%x",
                      app->tab_id, is_link, app->debug_pointer_x,
                      app->debug_pointer_y, modifiers);
        else
            debug_log("ClientWeb debug: tab %u hover target link=%d modifiers=0x%x",
                      app->tab_id, is_link, modifiers);
    }
}

static void on_web_size_allocate(GtkWidget *view, GtkAllocation *allocation,
                                 gpointer data)
{
    if (ClientWebCefView *state = cef_view_state(view)) {
        state->Resize(allocation->width, allocation->height);
        state->CreateBrowser();
    }
    if (debug_enabled()) {
        auto *app = static_cast<ClientWeb *>(data);
        debug_log("ClientWeb debug: tab %u Chromium view size %dx%d",
                  app->tab_id, allocation->width, allocation->height);
    }
}

static gboolean on_web_draw(GtkWidget *view, cairo_t *cr, gpointer)
{
    ClientWebCefView *state = cef_view_state(view);
    return state ? state->Draw(cr) : FALSE;
}

static void on_title_changed(GObject *object, GParamSpec *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    GtkWidget *view = GTK_WIDGET(object);
    BrowserSubtab *subtab = find_browser_subtab(app, view);
    if (!subtab)
        return;
    const gchar *title = app->webkit->get_title(view);
    const std::string page_title = title && *title ? title : "New Page";
    std::string browser_title = page_title;
    if (subtab->private_mode)
        browser_title = "Private - " + browser_title;
    gtk_label_set_text(GTK_LABEL(subtab->tab_title), browser_title.c_str());
    if (view != app->web_view)
        return;

    std::string window_title = title && *title ? title : "ClientWeb";
    if (subtab->private_mode)
        window_title = "Private - " + window_title;
    gtk_label_set_text(GTK_LABEL(app->tab_title), window_title.c_str());
    GtkNotebook *notebook = GTK_NOTEBOOK(app->owner->notebook);
    if (gtk_notebook_get_nth_page(
            notebook, gtk_notebook_get_current_page(notebook)) == app->page)
        set_window_title(app->owner, window_title.c_str());
}

static gboolean on_web_decide_policy(GtkWidget *view, gpointer decision,
                                     gint decision_type, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (debug_enabled())
        debug_log("ClientWeb debug: tab %u navigation policy type %d",
                  app ? app->tab_id : 0, decision_type);
    constexpr gint response_action = 2; // WEBKIT_POLICY_DECISION_TYPE_RESPONSE
    if (decision_type == response_action) {
        if (!app || app->closing)
            return FALSE;
        void *response =
            app->webkit->response_policy_decision_get_response(decision);
        const gchar *mime_type = response ?
            app->webkit->uri_response_get_mime_type(response) : nullptr;
        const gboolean mime_supported =
            app->webkit->response_policy_decision_is_mime_type_supported(decision);
        if (!mime_supported) {
            if (debug_enabled())
                debug_log("ClientWeb debug: tab %u forcing unsupported MIME download (mime=%s)",
                          app->tab_id,
                          mime_type && *mime_type ? mime_type : "unknown");
            app->webkit->policy_decision_download(decision);
            return TRUE;
        }
        return FALSE;
    }

    (void)view;
    return FALSE;
}

static gboolean on_web_context_menu(GtkWidget *, gpointer menu, GdkEvent *,
                                    gpointer hit_test, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    const gboolean is_link = app->webkit->hit_test_context_is_link(hit_test);
    const gchar *link_uri = app->webkit->hit_test_get_link_uri(hit_test);
    const gboolean is_image = app->webkit->hit_test_context_is_image(hit_test);
    const gchar *image_uri = app->webkit->hit_test_get_image_uri(hit_test);
    if (debug_enabled())
        debug_log("ClientWeb debug: context menu in tab %u (link=%d uri=%d "
                  "image=%d image-uri=%d)",
                  app->tab_id, is_link, link_uri && *link_uri,
                  is_image, image_uri && *image_uri);

    app->context_link_uri = is_link && link_uri && *link_uri ?
        normalize_url(link_uri) : "";
    app->context_image_uri = is_image && image_uri && *image_uri ?
        normalize_url(image_uri) : "";
    if (app->context_link_uri.empty() && app->context_image_uri.empty())
        return FALSE;

    constexpr gint open_link_in_new_window_action = 2;
    constexpr gint open_image_in_new_window_action = 5;
    GList *items = app->webkit->context_menu_get_items(menu);
    for (GList *item = items; item;) {
        GList *next = item->next;
        const gint action =
            app->webkit->context_menu_item_get_stock_action(item->data);
        if ((!app->context_link_uri.empty() &&
             action == open_link_in_new_window_action) ||
            (!app->context_image_uri.empty() &&
             action == open_image_in_new_window_action))
            app->webkit->context_menu_remove(menu, item->data);
        item = next;
    }

    if (!app->context_link_uri.empty()) {
        void *here_item = app->webkit->context_menu_item_new_from_gaction(
            G_ACTION(app->open_link_here_action), "Open Link in This Tab", nullptr);
        if (here_item)
            app->webkit->context_menu_append(menu, here_item);
        void *item = app->webkit->context_menu_item_new_from_gaction(
            G_ACTION(app->open_link_action), "Open in New Tab", nullptr);
        if (item)
            app->webkit->context_menu_append(menu, item);
        void *window_item = app->webkit->context_menu_item_new_from_gaction(
            G_ACTION(app->open_link_window_action),
            "Open Link in New Window", nullptr);
        if (window_item)
            app->webkit->context_menu_append(menu, window_item);
        void *private_item = app->webkit->context_menu_item_new_from_gaction(
            G_ACTION(app->open_private_link_action),
            "Open Link in Private Window", nullptr);
        if (private_item)
            app->webkit->context_menu_append(menu, private_item);
        void *copy_item = app->webkit->context_menu_item_new_from_gaction(
            G_ACTION(app->copy_link_action), "Copy Link Address", nullptr);
        if (copy_item)
            app->webkit->context_menu_append(menu, copy_item);
    }
    if (!app->context_image_uri.empty()) {
        void *image_item = app->webkit->context_menu_item_new_from_gaction(
            G_ACTION(app->open_image_window_action),
            "Open Image in New Window", nullptr);
        if (image_item)
            app->webkit->context_menu_append(menu, image_item);
    }
    return FALSE;
}

static void on_open_link_here(GSimpleAction *, GVariant *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (app->context_link_uri.empty())
        return;
    gtk_entry_set_text(GTK_ENTRY(app->address), app->context_link_uri.c_str());
    load_address(app, app->private_mode || app->private_mode_persistent);
}

static void on_open_link_in_new_tab(GSimpleAction *, GVariant *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (!app->context_link_uri.empty())
        create_browser_subtab(app, app->context_link_uri.c_str(),
                              app->private_mode ||
                              app->private_mode_persistent, nullptr,
                              app->web_view);
}

static void on_open_link_in_new_window(GSimpleAction *, GVariant *,
                                       gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (!app || app->context_link_uri.empty())
        return;
    const bool private_mode = app->owner->private_window ||
        app->private_window || app->private_mode ||
        app->private_mode_persistent;
    if (!create_child_window(app, private_mode,
                             app->context_link_uri.c_str())) {
        error_log("ClientWeb: could not open context link in a new window.");
        return;
    }
    if (debug_enabled())
        debug_log("context action opened link in new window tab=%u private=%d",
                  app->tab_id, private_mode);
}

static void on_open_image_in_new_window(GSimpleAction *, GVariant *,
                                        gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (!app || app->context_image_uri.empty())
        return;
    const bool private_mode = app->owner->private_window ||
        app->private_window || app->private_mode ||
        app->private_mode_persistent;
    if (!create_child_window(app, private_mode,
                             app->context_image_uri.c_str())) {
        error_log("ClientWeb: could not open context image in a new window.");
        return;
    }
    if (debug_enabled())
        debug_log("context action opened image in new window tab=%u private=%d",
                  app->tab_id, private_mode);
}

static void on_open_link_in_private_window(GSimpleAction *, GVariant *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (!app->context_link_uri.empty()) {
        const std::string uri = app->context_link_uri;
        create_private_window(app, uri);
    }
}

static void on_copy_link(GSimpleAction *, GVariant *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (!app->context_link_uri.empty())
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                               app->context_link_uri.c_str(), -1);
}

static std::string clean_socket_field(const gchar *value)
{
    std::string field = value ? value : "";
    for (char &character : field) {
        if (character == '\t' || character == '\r' || character == '\n')
            character = ' ';
    }
    return field;
}

static std::string current_bookmark_reply(ClientWeb *app)
{
    if (app->private_mode)
        return "ERR\tPrivate pages cannot be bookmarked.\n";
    if (!gtk_widget_get_visible(app->browser_page))
        return "ERR\tThere is no webpage currently being shown.\n";
    const gchar *uri = app->webkit->get_uri(app->web_view);
    if (!uri || !(g_str_has_prefix(uri, "http://") ||
                  g_str_has_prefix(uri, "https://") ||
                  g_str_has_prefix(uri, "ftp://") ||
                  g_str_has_prefix(uri, "file://")))
        return "ERR\tThere is no bookmarkable webpage open.\n";
    const gchar *title = app->webkit->get_title(app->web_view);
    return "OK\t" + clean_socket_field(title && *title ? title : uri) +
           "\t" + clean_socket_field(uri) + "\n";
}

static void send_socket_reply(GSocket *socket, const std::string &response)
{
    size_t sent = 0;
    while (sent < response.size()) {
        const gssize amount = g_socket_send(socket, response.data() + sent,
                                            response.size() - sent, nullptr, nullptr);
        if (amount <= 0)
            return;
        sent += static_cast<size_t>(amount);
    }
}

static void hide_browser_preserving_page(ClientWeb *app)
{
    gtk_widget_hide(app->address);
    if (app->page_address_status)
        gtk_widget_hide(app->page_address_status);
    app->address_visible = false;
    gtk_widget_hide(app->browser_page);

    const gchar *tab_title =
        app->private_mode ? "Private - Terminal" : "Terminal";
    gtk_label_set_text(GTK_LABEL(app->tab_title), tab_title);
    GtkNotebook *notebook = GTK_NOTEBOOK(app->owner->notebook);
    if (gtk_notebook_get_nth_page(
            notebook, gtk_notebook_get_current_page(notebook)) == app->page)
        set_window_title(app->owner,
                         app->private_mode ? "Private - ClientWeb" :
                                             "ClientWeb");
    gtk_widget_grab_focus(app->terminal);
}

static void unhide_browser_preserving_page(ClientWeb *app)
{
    show_browser(app);
    on_title_changed(G_OBJECT(app->web_view), nullptr, app);
    gtk_widget_grab_focus(app->terminal);
}

static gboolean on_socket_incoming(GSocketService *, GSocketConnection *connection,
                                   GObject *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    GSocket *socket = g_socket_connection_get_socket(connection);
    g_socket_set_timeout(socket, 2);
    gchar buffer[8192];
    GError *error = nullptr;
    gssize count = g_socket_receive(socket, buffer, sizeof(buffer) - 1,
                                    nullptr, &error);
    if (count > 0) {
        std::string request(buffer, static_cast<size_t>(count));
        const auto newline = request.find('\n');
        if (newline != std::string::npos)
            request.resize(newline);
        if (request == "__CLIENTWEB_PRIVATE_MODE_ON__") {
            send_socket_reply(socket, set_private_mode(app, true, true) ?
                              "OK\n" : "ERR\tCould not enter private mode.\n");
        } else if (request == "__CLIENTWEB_PRIVATE_MODE_OFF__") {
            if (app->private_window)
                send_socket_reply(socket,
                    "ERR\tPrivate windows stay private; close the window to exit.\n");
            else
                send_socket_reply(socket,
                    set_private_mode(app, false, false) ?
                    "OK\n" : "ERR\tCould not leave private mode.\n");
        } else if (request == "__CLIENTWEB_CLOSE__") {
            if (app->owner->embedded && app->owner->native_host) {
                ClientWebWindow *owner = app->owner;
                send_socket_reply(socket, "OK\n");
                g_idle_add(+[](gpointer data) -> gboolean {
                    destroy_owner_window(
                        static_cast<ClientWebWindow *>(data));
                    return G_SOURCE_REMOVE;
                }, owner);
                return TRUE;
            }
            gtk_widget_hide(app->address);
            if (app->page_address_status)
                gtk_widget_hide(app->page_address_status);
            app->address_visible = false;
            if (app->private_mode && !app->private_mode_persistent)
                set_private_mode(app, false, false);
            gtk_widget_hide(app->browser_page);
            const gchar *tab_title = app->private_mode_persistent ?
                                     "Private - Terminal" : "Terminal";
            gtk_label_set_text(GTK_LABEL(app->tab_title), tab_title);
            GtkNotebook *notebook = GTK_NOTEBOOK(app->owner->notebook);
            if (gtk_notebook_get_nth_page(
                    notebook, gtk_notebook_get_current_page(notebook)) == app->page)
                set_window_title(app->owner,
                                 app->private_mode_persistent ?
                                 "Private - ClientWeb" : "ClientWeb");
            gtk_widget_grab_focus(app->terminal);
        } else if (request == "__CLIENTWEB_HIDE__") {
            hide_browser_preserving_page(app);
        } else if (request == "__CLIENTWEB_UNHIDE__") {
            unhide_browser_preserving_page(app);
        } else if (request == "__CLIENTWEB_BACK__") {
            if (app->webkit->can_go_back(app->web_view))
                app->webkit->go_back(app->web_view);
        } else if (request == "__CLIENTWEB_FORWARD__") {
            if (app->webkit->can_go_forward(app->web_view))
                app->webkit->go_forward(app->web_view);
        } else if (request == "__CLIENTWEB_RELOAD__") {
            reload_web_view(app, app->web_view, "terminal-command");
            send_socket_reply(socket, "OK\n");
        } else if (request == "__CLIENTWEB_BOOKMARK_ADD__") {
            send_socket_reply(socket, current_bookmark_reply(app));
        } else if (request.empty()) {
            show_browser(app);
            gtk_widget_show(app->address);
            app->address_visible = true;
            gtk_widget_grab_focus(app->address);
        } else if (request.rfind("__CLIENTWEB_PRIVATE__\t", 0) == 0) {
            const std::string target =
                request.substr(std::string("__CLIENTWEB_PRIVATE__\t").size());
            gtk_entry_set_text(GTK_ENTRY(app->address), target.c_str());
            load_address(app, true);
            gtk_widget_grab_focus(app->terminal);
        } else {
            gtk_entry_set_text(GTK_ENTRY(app->address), request.c_str());
            load_address(app, app->private_mode ||
                               app->private_mode_persistent ||
                               app->private_window);
            gtk_widget_grab_focus(app->terminal);
        }
    }
    if (error)
        g_error_free(error);
    return TRUE;
}

static bool start_control_socket(ClientWeb *app)
{
    const gchar *runtime = g_get_user_runtime_dir();
    if (!runtime || !*runtime)
        return false;
    app->socket_path = g_strdup_printf("%s/clientweb-%u-%u-%u.sock", runtime,
                                       static_cast<unsigned>(getpid()),
                                       app->owner->window_id, app->tab_id);
    app->service = g_socket_service_new();
    GSocketAddress *address = g_unix_socket_address_new(app->socket_path);
    GError *error = nullptr;
    const gboolean added = g_socket_listener_add_address(
        G_SOCKET_LISTENER(app->service), address, G_SOCKET_TYPE_STREAM,
        G_SOCKET_PROTOCOL_DEFAULT, nullptr, nullptr, &error);
    g_object_unref(address);
    if (!added) {
        error_log("ClientWeb: could not create its local control socket: %s",
                  error ? error->message : "unknown error");
        g_clear_error(&error);
        return false;
    }
    if (g_chmod(app->socket_path, 0600) != 0) {
        error_log("ClientWeb: could not secure its local control socket.");
        g_socket_listener_close(G_SOCKET_LISTENER(app->service));
        return false;
    }
    g_signal_connect(app->service, "incoming",
                     G_CALLBACK(on_socket_incoming), app);
    g_socket_service_start(app->service);
    return true;
}

static std::string executable_directory()
{
    gchar *path = g_file_read_link("/proc/self/exe", nullptr);
    if (!path)
        return ".";
    gchar *directory = g_path_get_dirname(path);
    std::string result(directory);
    g_free(directory);
    g_free(path);
    return result;
}

static gboolean focus_terminal(gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    app->focus_source_id = 0;
    gtk_widget_grab_focus(app->terminal);
    return G_SOURCE_REMOVE;
}

static void on_terminal_child_exited(VteTerminal *, gint, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (!app->closing)
        close_tab(app);
}

static void on_close_tab_clicked(GtkButton *, gpointer data)
{
    close_tab(static_cast<ClientWeb *>(data));
}

static void close_tab(ClientWeb *app)
{
    if (!app || app->closing)
        return;

    app->closing = true;
    ClientWebWindow *owner = app->owner;
    if (owner->tabs.size() <= 1) {
        destroy_owner_window(owner);
        return;
    }

    const gint page_number =
        gtk_notebook_page_num(GTK_NOTEBOOK(owner->notebook), app->page);
    auto tab = std::find(owner->tabs.begin(), owner->tabs.end(), app);
    if (tab != owner->tabs.end())
        owner->tabs.erase(tab);
    cleanup_tab(app);
    if (page_number >= 0)
        gtk_notebook_remove_page(GTK_NOTEBOOK(owner->notebook), page_number);
    delete app;
}

static void cleanup_tab(ClientWeb *app)
{
    app->closing = true;
    for (DownloadInfo *download : app->downloads) {
        if (download)
            download->app = nullptr;
    }
    app->downloads.clear();
    if (app->focus_source_id) {
        g_source_remove(app->focus_source_id);
        app->focus_source_id = 0;
    }
    if (app->split_source_id) {
        g_source_remove(app->split_source_id);
        app->split_source_id = 0;
    }
    if (app->terminal)
        g_signal_handlers_disconnect_by_data(app->terminal, app);
    if (app->tab_close_button)
        g_signal_handlers_disconnect_by_data(app->tab_close_button, app);
    for (BrowserSubtab *subtab : app->browser_tabs) {
        if (subtab->unresponsive_recovery_source_id) {
            g_source_remove(subtab->unresponsive_recovery_source_id);
            subtab->unresponsive_recovery_source_id = 0;
        }
        if (subtab->web_view) {
            g_signal_handlers_disconnect_by_data(subtab->web_view, app);
            app->webkit->stop_loading(subtab->web_view);
        }
        delete subtab;
    }
    app->browser_tabs.clear();
    if (app->service) {
        g_socket_service_stop(app->service);
        g_socket_listener_close(G_SOCKET_LISTENER(app->service));
        g_object_unref(app->service);
        app->service = nullptr;
    }
    if (app->socket_path) {
        g_unlink(app->socket_path);
        g_free(app->socket_path);
        app->socket_path = nullptr;
    }
    if (app->bash_rc_path) {
        g_unlink(app->bash_rc_path);
        g_free(app->bash_rc_path);
        app->bash_rc_path = nullptr;
    }
    if (app->open_link_action) {
        g_signal_handlers_disconnect_by_data(app->open_link_action, app);
        g_object_unref(app->open_link_action);
        app->open_link_action = nullptr;
    }
    if (app->open_private_link_action) {
        g_signal_handlers_disconnect_by_data(app->open_private_link_action, app);
        g_object_unref(app->open_private_link_action);
        app->open_private_link_action = nullptr;
    }
    if (app->open_link_here_action) {
        g_signal_handlers_disconnect_by_data(app->open_link_here_action, app);
        g_object_unref(app->open_link_here_action);
        app->open_link_here_action = nullptr;
    }
    if (app->copy_link_action) {
        g_signal_handlers_disconnect_by_data(app->copy_link_action, app);
        g_object_unref(app->copy_link_action);
        app->copy_link_action = nullptr;
    }
}

static void delete_closed_window_owners()
{
    for (ClientWebWindow *owner : closed_window_owners)
        delete owner;
    closed_window_owners.clear();
}

static gboolean delete_closed_window_owners_idle(gpointer)
{
    delete_closed_window_owners();
    return G_SOURCE_REMOVE;
}

static void on_window_destroy(GtkWidget *, gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    owner->closing = true;
    for (ClientWebWindow *other : live_window_owners) {
        if (other != owner && other->parent == owner)
            other->parent = owner->parent;
    }
    live_window_owners.erase(
        std::remove(live_window_owners.begin(), live_window_owners.end(), owner),
        live_window_owners.end());
    for (ClientWeb *tab : owner->tabs) {
        cleanup_tab(tab);
        delete tab;
    }
    owner->tabs.clear();
    if (live_window_count > 0)
        --live_window_count;
    if (owner->delete_when_closed)
        closed_window_owners.push_back(owner);
    if (live_window_count == 0 && !native_plugin_mode)
        gtk_main_quit();
    else if (!closed_window_owners.empty())
        g_idle_add_full(G_PRIORITY_LOW, delete_closed_window_owners_idle,
                        nullptr, nullptr);
}

static gsize terminal_range_length(VteTerminal *terminal, TerminalCell start,
                                   TerminalCell end)
{
    gsize length = 0;
    g_free(vte_terminal_get_text_range_format(
        terminal, VTE_FORMAT_TEXT, start.row, start.col, end.row, end.col,
        &length));
    return length;
}

static long terminal_row_end(VteTerminal *terminal, long row, long columns)
{
    const gsize length =
        terminal_range_length(terminal, {0, row}, {columns, row});
    if (!length)
        return 0;

    long first = 1;
    long last = columns;
    while (first < last) {
        const long middle = first + (last - first) / 2;
        if (terminal_range_length(terminal, {0, row}, {middle, row}) < length)
            first = middle + 1;
        else
            last = middle;
    }

    g_autofree gchar *glyph = vte_terminal_get_text_range_format(
        terminal, VTE_FORMAT_TEXT, row, first - 1, row, first, nullptr);
    if (!glyph || !*glyph)
        return first;
    if (*glyph == '\t')
        return std::min(columns, ((first - 1) / 8 + 1) * 8);
    const gunichar character = g_utf8_get_char(glyph);
    const bool wide = g_unichar_iswide(character) ||
        (vte_terminal_get_cjk_ambiguous_width(terminal) == 2 &&
         g_unichar_iswide_cjk(character));
    return std::min(columns, first + wide);
}

static long terminal_before_glyph(VteTerminal *terminal, long row, long column)
{
    while (column > 0 &&
           !terminal_range_length(terminal, {column, row}, {column + 1, row}))
        --column;
    return column;
}

static long terminal_after_glyph(VteTerminal *terminal, long row, long column,
                                 long end)
{
    ++column;
    while (column < end &&
           !terminal_range_length(terminal, {column, row}, {column + 1, row}))
        ++column;
    return column;
}

static bool terminal_has_line_break(VteTerminal *terminal, long row,
                                    long columns)
{
    return terminal_range_length(terminal, {columns, row}, {0, row + 1}) != 0;
}

static GtkBorder terminal_padding(GtkWidget *terminal)
{
    GtkBorder padding;
    GtkStyleContext *style = gtk_widget_get_style_context(terminal);
    gtk_style_context_get_padding(style, gtk_style_context_get_state(style),
                                  &padding);
    return padding;
}

static gboolean draw_terminal_selection(GtkWidget *widget, cairo_t *cr,
                                        gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    const TerminalSelection &selection = app->selection;
    if (!selection.extending || !selection.has_range())
        return FALSE;

    auto *terminal = VTE_TERMINAL(widget);
    const double cell_width = vte_terminal_get_char_width(terminal);
    const double cell_height = vte_terminal_get_char_height(terminal);
    const long columns = vte_terminal_get_column_count(terminal);
    const long rows = vte_terminal_get_row_count(terminal);
    if (cell_width < 1 || cell_height < 1 || columns < 1 || rows < 1)
        return FALSE;

    GtkAdjustment *scroll =
        gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(terminal));
    const double offset = gtk_adjustment_get_value(scroll);
    const GtkBorder padding = terminal_padding(widget);
    const TerminalCell start = std::min(selection.anchor, selection.end);
    const TerminalCell end = std::max(selection.anchor, selection.end);

    cairo_save(cr);
    cairo_translate(cr, padding.left, padding.top);
    cairo_rectangle(cr, 0, 0, columns * cell_width, rows * cell_height);
    cairo_clip(cr);
    cairo_set_source_rgba(cr, 0.35, 0.6, 1.0, 0.35);
    for (long row = std::max(start.row, static_cast<long>(offset));
         row <= end.row && row < offset + rows; ++row) {
        const long left = row == start.row ? start.col : 0;
        long right = row == end.row ?
                     end.col : terminal_row_end(terminal, row, columns);
        if (row < end.row && right < columns &&
            terminal_has_line_break(terminal, row, columns))
            ++right;
        if (right > left)
            cairo_rectangle(cr, left * cell_width, (row - offset) * cell_height,
                            (right - left) * cell_width, cell_height);
    }
    cairo_fill(cr);
    cairo_set_source_rgba(cr, 0.76, 0.86, 1.0, 1.0);
    cairo_rectangle(cr,
                    std::min(selection.end.col * cell_width,
                             columns * cell_width - 2),
                    (selection.end.row - offset) * cell_height, 2, cell_height);
    cairo_fill(cr);
    cairo_restore(cr);
    return FALSE;
}

static bool copy_terminal_selection(GtkWidget *widget,
                                    const TerminalSelection &selection,
                                    GdkAtom clipboard)
{
    if (!selection.has_range())
        return false;
    const TerminalCell start = std::min(selection.anchor, selection.end);
    const TerminalCell end = std::max(selection.anchor, selection.end);
    g_autofree gchar *text = vte_terminal_get_text_range_format(
        VTE_TERMINAL(widget), VTE_FORMAT_TEXT, start.row, start.col,
        end.row, end.col, nullptr);
    if (!text || !*text)
        return false;
    gtk_clipboard_set_text(gtk_widget_get_clipboard(widget, clipboard), text, -1);
    return true;
}

static void clear_terminal_selection(ClientWeb *app)
{
    if (app->selection.extending)
        gtk_widget_queue_draw(app->terminal);
    app->selection.extending = false;
}

static long terminal_last_content_row(VteTerminal *terminal,
                                      GtkAdjustment *scroll, long columns)
{
    long cursor_row = 0;
    vte_terminal_get_cursor_position(terminal, nullptr, &cursor_row);
    long row = static_cast<long>(gtk_adjustment_get_upper(scroll)) - 1;
    while (row > cursor_row &&
           !terminal_range_length(terminal, {0, row}, {columns, row}))
        --row;
    return row;
}

static void extend_terminal_selection(ClientWeb *app, guint key)
{
    auto *terminal = VTE_TERMINAL(app->terminal);
    TerminalSelection &selection = app->selection;
    GtkAdjustment *scroll =
        gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(terminal));
    const long columns = vte_terminal_get_column_count(terminal);
    const long first_row = static_cast<long>(gtk_adjustment_get_lower(scroll));
    const long last_row = terminal_last_content_row(terminal, scroll, columns);
    if (last_row < first_row)
        return;

    if (!selection.extending || selection.anchor.row < first_row ||
        selection.anchor.row > last_row) {
        vte_terminal_unselect_all(terminal);
        TerminalCell cursor;
        vte_terminal_get_cursor_position(terminal, &cursor.col, &cursor.row);
        const long top = static_cast<long>(gtk_adjustment_get_value(scroll));
        const long bottom =
            top + vte_terminal_get_row_count(terminal) - 1;
        cursor.row = std::min(std::clamp(cursor.row, top, bottom), last_row);
        const long row_end = terminal_row_end(terminal, cursor.row, columns);
        cursor.col = std::clamp(cursor.col, 0L, row_end);
        if (cursor.col < row_end)
            cursor.col = terminal_before_glyph(terminal, cursor.row, cursor.col);
        selection.anchor = selection.end = cursor;
        selection.preferred_col = selection.end.col;
        selection.extending = true;
    }

    const bool had_range = selection.has_range();
    TerminalCell &at = selection.end;
    at.row = std::clamp(at.row, first_row, last_row);
    long end = terminal_row_end(terminal, at.row, columns);
    at.col = std::min(at.col, end);
    switch (key) {
    case GDK_KEY_Left:
        if (at.col > 0) {
            at.col = terminal_before_glyph(terminal, at.row, at.col - 1);
        } else if (at.row > first_row) {
            --at.row;
            at.col = terminal_row_end(terminal, at.row, columns);
            if (at.col > 0 &&
                !terminal_has_line_break(terminal, at.row, columns))
                at.col = terminal_before_glyph(terminal, at.row, at.col - 1);
        }
        selection.preferred_col = at.col;
        break;
    case GDK_KEY_Right:
        if (at.col < end) {
            at.col = terminal_after_glyph(terminal, at.row, at.col, end);
        } else if (at.row < last_row) {
            const bool hard_break =
                terminal_has_line_break(terminal, at.row, columns);
            ++at.row;
            at.col = 0;
            const long next_end = terminal_row_end(terminal, at.row, columns);
            if (!hard_break && next_end > 0)
                at.col = terminal_after_glyph(terminal, at.row, 0, next_end);
        }
        selection.preferred_col = at.col;
        break;
    case GDK_KEY_Up:
    case GDK_KEY_Down:
        at.row = std::clamp(at.row + (key == GDK_KEY_Up ? -1 : 1),
                            first_row, last_row);
        end = terminal_row_end(terminal, at.row, columns);
        at.col = std::min(selection.preferred_col, end);
        if (at.col < end)
            at.col = terminal_before_glyph(terminal, at.row, at.col);
        break;
    }

    gtk_adjustment_clamp_page(scroll, at.row, at.row + 1);
    gtk_widget_queue_draw(app->terminal);
    if (!copy_terminal_selection(app->terminal, selection, GDK_SELECTION_PRIMARY) &&
        had_range)
        gtk_clipboard_clear(
            gtk_widget_get_clipboard(app->terminal, GDK_SELECTION_PRIMARY));
}

static bool is_terminal_modifier_key(guint key)
{
    switch (key) {
    case GDK_KEY_Shift_L: case GDK_KEY_Shift_R:
    case GDK_KEY_Control_L: case GDK_KEY_Control_R:
    case GDK_KEY_Alt_L: case GDK_KEY_Alt_R:
    case GDK_KEY_Meta_L: case GDK_KEY_Meta_R:
    case GDK_KEY_Super_L: case GDK_KEY_Super_R:
    case GDK_KEY_Hyper_L: case GDK_KEY_Hyper_R:
    case GDK_KEY_ISO_Level3_Shift: case GDK_KEY_Mode_switch:
    case GDK_KEY_Caps_Lock: case GDK_KEY_Num_Lock:
    case GDK_KEY_Scroll_Lock:
        return true;
    default:
        return false;
    }
}

static void on_terminal_menu_copy(GtkMenuItem *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (!copy_terminal_selection(app->terminal, app->selection,
                                 GDK_SELECTION_CLIPBOARD))
        vte_terminal_copy_clipboard_format(VTE_TERMINAL(app->terminal),
                                           VTE_FORMAT_TEXT);
}

static void on_terminal_menu_paste(GtkMenuItem *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    gtk_widget_grab_focus(app->terminal);
    vte_terminal_paste_clipboard(VTE_TERMINAL(app->terminal));
}

static void on_terminal_menu_select_all(GtkMenuItem *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    clear_terminal_selection(app);
    vte_terminal_select_all(VTE_TERMINAL(app->terminal));
}

static void on_terminal_menu_clear_selection(GtkMenuItem *, gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    clear_terminal_selection(app);
    vte_terminal_unselect_all(VTE_TERMINAL(app->terminal));
}

static void on_terminal_menu_selection_done(GtkWidget *menu, gpointer)
{
    gtk_widget_destroy(menu);
}

static GtkWidget *make_terminal_context_menu(ClientWeb *app)
{
    GtkWidget *menu = gtk_menu_new();
    GtkWidget *copy = gtk_menu_item_new_with_label("Copy");
    GtkWidget *paste = gtk_menu_item_new_with_label("Paste");
    GtkWidget *select_all = gtk_menu_item_new_with_label("Select All");
    GtkWidget *clear_selection =
        gtk_menu_item_new_with_label("Clear Selection");
    const bool has_selection = app->selection.has_range() ||
        vte_terminal_get_has_selection(VTE_TERMINAL(app->terminal));
    gtk_widget_set_sensitive(copy, has_selection);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), copy);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), paste);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu),
                          gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), select_all);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), clear_selection);
    g_signal_connect(copy, "activate", G_CALLBACK(on_terminal_menu_copy), app);
    g_signal_connect(paste, "activate",
                     G_CALLBACK(on_terminal_menu_paste), app);
    g_signal_connect(select_all, "activate",
                     G_CALLBACK(on_terminal_menu_select_all), app);
    g_signal_connect(clear_selection, "activate",
                     G_CALLBACK(on_terminal_menu_clear_selection), app);
    g_signal_connect(menu, "selection-done",
                     G_CALLBACK(on_terminal_menu_selection_done), nullptr);
    gtk_widget_show_all(menu);
    return menu;
}

static gboolean on_terminal_button_press(GtkWidget *, GdkEventButton *event,
                                         gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (event->button == GDK_BUTTON_PRIMARY) {
        clear_terminal_selection(app);
        return FALSE;
    }
    if (event->button != GDK_BUTTON_SECONDARY)
        return FALSE;

    GtkWidget *menu = make_terminal_context_menu(app);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent *>(event));
    return TRUE;
}

static bool handle_browser_visibility_shortcut(ClientWeb *app, guint keyval,
                                               guint state)
{
    const GdkModifierType modifiers = static_cast<GdkModifierType>(
        state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_MOD1_MASK));
    if (modifiers != (GDK_CONTROL_MASK | GDK_SHIFT_MASK))
        return false;

    const guint key = gdk_keyval_to_upper(keyval);
    if (key == GDK_KEY_H) {
        if (debug_enabled())
            debug_log("ClientWeb debug: tab %u hide shortcut intercepted",
                      app->tab_id);
        hide_browser_preserving_page(app);
        return true;
    }
    if (key == GDK_KEY_O) {
        if (debug_enabled())
            debug_log("ClientWeb debug: tab %u unhide shortcut intercepted",
                      app->tab_id);
        unhide_browser_preserving_page(app);
        return true;
    }
    return false;
}

static gboolean on_terminal_key_press(GtkWidget *widget, GdkEventKey *event,
                                      gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    auto *terminal = VTE_TERMINAL(widget);
    const GdkModifierType modifiers = static_cast<GdkModifierType>(
        event->state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_MOD1_MASK));
    if (handle_browser_visibility_shortcut(app, event->keyval, event->state))
        return TRUE;
    if (handle_window_shortcut(app, event->keyval, event->state))
        return TRUE;
    const bool copy_key = gdk_keyval_to_upper(event->keyval) == GDK_KEY_C;
    const bool paste_key = gdk_keyval_to_upper(event->keyval) == GDK_KEY_V;

    if (modifiers == GDK_CONTROL_MASK && copy_key &&
        (app->selection.has_range() ||
         vte_terminal_get_has_selection(terminal))) {
        if (!copy_terminal_selection(widget, app->selection,
                                     GDK_SELECTION_CLIPBOARD))
            vte_terminal_copy_clipboard_format(terminal, VTE_FORMAT_TEXT);
        return TRUE;
    }
    if ((modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK) && copy_key) ||
        (modifiers == GDK_CONTROL_MASK &&
         event->keyval == GDK_KEY_Insert)) {
        if (!copy_terminal_selection(widget, app->selection,
                                     GDK_SELECTION_CLIPBOARD))
            vte_terminal_copy_clipboard_format(terminal, VTE_FORMAT_TEXT);
        return TRUE;
    }
    if ((modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK) && paste_key) ||
        (modifiers == GDK_SHIFT_MASK &&
         (event->keyval == GDK_KEY_Insert ||
          event->keyval == GDK_KEY_KP_Insert))) {
        vte_terminal_paste_clipboard(terminal);
        return TRUE;
    }
    if (modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK) &&
        gdk_keyval_to_upper(event->keyval) == GDK_KEY_A) {
        clear_terminal_selection(app);
        vte_terminal_select_all(terminal);
        return TRUE;
    }
    if (modifiers == GDK_SHIFT_MASK) {
        switch (event->keyval) {
        case GDK_KEY_Left: case GDK_KEY_Right:
        case GDK_KEY_Up: case GDK_KEY_Down:
            extend_terminal_selection(app, event->keyval);
            return TRUE;
        }
    }

    const bool dismiss =
        event->keyval == GDK_KEY_Escape && app->selection.has_range();
    if (!is_terminal_modifier_key(event->keyval))
        clear_terminal_selection(app);
    if (dismiss)
        return TRUE;
    return FALSE;
}

static void on_terminal_drag_data_received(GtkWidget *widget,
                                          GdkDragContext *context,
                                          gint, gint,
                                          GtkSelectionData *selection_data,
                                          guint, guint time, gpointer)
{
    gchar **uris = gtk_selection_data_get_uris(selection_data);
    std::string insertion;
    bool inserted = false;

    for (gchar **uri = uris; uri && *uri; ++uri) {
        gchar *hostname = nullptr;
        GError *error = nullptr;
        gchar *filename = g_filename_from_uri(*uri, &hostname, &error);
        const bool local = filename &&
            (!hostname || !*hostname ||
             g_ascii_strcasecmp(hostname, "localhost") == 0);
        bool safe_path = local;
        if (safe_path) {
            for (const guchar *byte =
                     reinterpret_cast<const guchar *>(filename);
                 *byte; ++byte) {
                if (g_ascii_iscntrl(*byte)) {
                    safe_path = false;
                    break;
                }
            }
        }

        if (safe_path) {
            gchar *quoted = g_shell_quote(filename);
            if (inserted)
                insertion += ' ';
            insertion += quoted;
            inserted = true;
            g_free(quoted);
        }

        g_free(filename);
        g_free(hostname);
        g_clear_error(&error);
    }

    if (inserted) {
        insertion += ' ';
        vte_terminal_feed_child(VTE_TERMINAL(widget), insertion.c_str(),
                                static_cast<gssize>(insertion.size()));
    }
    g_strfreev(uris);
    gtk_drag_finish(context, inserted, FALSE, time);
}

static ClientWeb *current_client_tab(ClientWebWindow *owner)
{
    const gint page_number =
        gtk_notebook_get_current_page(GTK_NOTEBOOK(owner->notebook));
    if (page_number < 0)
        return nullptr;
    GtkWidget *page =
        gtk_notebook_get_nth_page(GTK_NOTEBOOK(owner->notebook), page_number);
    for (ClientWeb *candidate : owner->tabs)
        if (candidate->page == page)
            return candidate;
    return nullptr;
}

static gboolean on_window_key_press(GtkWidget *, GdkEventKey *event, gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    if (event->keyval == GDK_KEY_F11 &&
        !(event->state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK |
                          GDK_MOD1_MASK))) {
        toggle_window_fullscreen(owner);
        return TRUE;
    }
    ClientWeb *app = current_client_tab(owner);
    if (!app)
        return FALSE;
    if (handle_browser_visibility_shortcut(app, event->keyval, event->state))
        return TRUE;
    if (handle_window_shortcut(app, event->keyval, event->state))
        return TRUE;
    if ((event->state & GDK_CONTROL_MASK) &&
        (event->keyval == GDK_KEY_l || event->keyval == GDK_KEY_L)) {
        const bool in_browser = gtk_widget_get_visible(app->browser_page);
        if (in_browser || (event->state & GDK_SHIFT_MASK)) {
            show_browser(app);
            gtk_widget_show(app->address);
            app->address_visible = true;
            gtk_widget_grab_focus(app->address);
            gtk_editable_select_region(GTK_EDITABLE(app->address), 0, -1);
            return TRUE;
        }
    }
    if (event->keyval == GDK_KEY_Escape && app->address_visible) {
        gtk_widget_hide(app->address);
        app->address_visible = false;
        gtk_widget_grab_focus(app->web_view);
        return TRUE;
    }
    const bool browser_visible = gtk_widget_get_visible(app->browser_page);
    if (browser_visible && (event->state & GDK_MOD1_MASK) &&
        event->keyval == GDK_KEY_Left) {
        if (app->webkit->can_go_back(app->web_view))
            app->webkit->go_back(app->web_view);
        return TRUE;
    }
    if (browser_visible && (event->state & GDK_MOD1_MASK) &&
        event->keyval == GDK_KEY_Right) {
        if (app->webkit->can_go_forward(app->web_view))
            app->webkit->go_forward(app->web_view);
        return TRUE;
    }
    const bool control = (event->state & GDK_CONTROL_MASK) != 0;
    if (browser_visible &&
        (event->keyval == GDK_KEY_F5 ||
         (control && (event->keyval == GDK_KEY_r ||
                      event->keyval == GDK_KEY_R)))) {
        reload_web_view(app, app->web_view, "window-key");
        return TRUE;
    }
    return FALSE;
}

static void add_shortcut_heading(GtkGrid *grid, gint *row,
                                 const gchar *heading)
{
    GtkWidget *label = gtk_label_new(nullptr);
    gchar *markup = g_markup_printf_escaped("<b>%s</b>", heading);
    gtk_label_set_markup(GTK_LABEL(label), markup);
    g_free(markup);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_margin_top(label, 10);
    gtk_grid_attach(grid, label, 0, (*row)++, 2, 1);
}

static void add_shortcut_row(GtkGrid *grid, gint *row, const gchar *keys,
                             const gchar *description)
{
    GtkWidget *key_label = gtk_label_new(keys);
    GtkWidget *description_label = gtk_label_new(description);
    gtk_widget_set_halign(key_label, GTK_ALIGN_START);
    gtk_widget_set_halign(description_label, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(description_label), 0.0f);
    gtk_label_set_line_wrap(GTK_LABEL(description_label), TRUE);
    gtk_grid_attach(grid, key_label, 0, (*row), 1, 1);
    gtk_grid_attach(grid, description_label, 1, (*row)++, 1, 1);
}

static void on_shortcuts_dialog_response(GtkDialog *dialog, gint, gpointer)
{
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void on_shortcuts_dialog_destroy(GtkWidget *, gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    owner->shortcuts_dialog = nullptr;
}

static void on_show_keyboard_shortcuts(GtkMenuItem *, gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    if (owner->shortcuts_dialog) {
        gtk_window_present(GTK_WINDOW(owner->shortcuts_dialog));
        return;
    }

    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        "Keyboard Shortcuts", GTK_WINDOW(owner->window),
        GTK_DIALOG_DESTROY_WITH_PARENT, "_Close", GTK_RESPONSE_CLOSE, nullptr);
    owner->shortcuts_dialog = dialog;
    gtk_window_set_default_size(GTK_WINDOW(dialog), 560, 500);
    g_signal_connect(dialog, "response",
                     G_CALLBACK(on_shortcuts_dialog_response), nullptr);
    g_signal_connect(dialog, "destroy",
                     G_CALLBACK(on_shortcuts_dialog_destroy), owner);

    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 20);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_widget_set_margin_start(grid, 18);
    gtk_widget_set_margin_end(grid, 18);
    gtk_widget_set_margin_top(grid, 14);
    gtk_widget_set_margin_bottom(grid, 14);
    gtk_container_add(GTK_CONTAINER(scroll), grid);

    gint row = 0;
    add_shortcut_heading(GTK_GRID(grid), &row, "Terminal");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Shift+C", "Copy selection");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Shift+V", "Paste");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Insert", "Copy selection");
    add_shortcut_row(GTK_GRID(grid), &row, "Shift+Insert", "Paste");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+C",
                     "Copy when text is selected; otherwise interrupt the command");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Shift+A", "Select all");
    add_shortcut_row(GTK_GRID(grid), &row, "Shift+Arrow",
                     "Extend or shrink the keyboard text selection");
    add_shortcut_row(GTK_GRID(grid), &row, "Esc",
                     "Clear selection or cancel address entry");
    add_shortcut_row(GTK_GRID(grid), &row, "Right-click",
                     "Open the terminal context menu");

    add_shortcut_heading(GTK_GRID(grid), &row, "Browser");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+L", "Focus the address bar");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Shift+H", "Hide the browser");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Shift+O", "Restore the browser");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Shift+T",
                     "Open a browser-only tab");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Shift+U",
                     "GTK/VTE Unicode input; not used to restore the browser");
    add_shortcut_row(GTK_GRID(grid), &row, "Alt+Left / Alt+Right",
                     "Go back or forward");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+R / F5", "Reload the page");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl++", "Zoom in");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+-", "Zoom out");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+0", "Restore original zoom");
    add_shortcut_row(GTK_GRID(grid), &row, "Right-click link",
                     "Show link actions");

    add_shortcut_heading(GTK_GRID(grid), &row, "Tabs and Windows");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+T", "Open a terminal tab");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+W", "Open a new window");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Q", "Close this window");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Shift+Q",
                     "Close all ClientWeb windows");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+X",
                     "Close all other windows");
    add_shortcut_row(GTK_GRID(grid), &row, "Ctrl+Shift+X",
                     "Close child windows of this window");
    add_shortcut_row(GTK_GRID(grid), &row, "F11",
                     "Toggle fullscreen (exit restores the previous window size)");
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),
                       scroll, TRUE, TRUE, 0);
    gtk_widget_show_all(dialog);
    gtk_window_present(GTK_WINDOW(dialog));
}

static GtkWidget *make_header_menu_button(ClientWebWindow *owner,
                                          const gchar *label,
                                          const WindowMenuEntry *entries,
                                          gsize entry_count)
{
    GtkWidget *menu = gtk_menu_new();
    for (gsize i = 0; i < entry_count; ++i) {
        GtkWidget *item = entries[i].separator ?
            gtk_separator_menu_item_new() :
            gtk_menu_item_new_with_label(entries[i].label);
        if (!entries[i].separator) {
            g_object_set_data(G_OBJECT(item), "clientweb-menu-action",
                GINT_TO_POINTER(static_cast<int>(entries[i].action) + 1));
            g_signal_connect(item, "activate",
                             G_CALLBACK(on_window_menu_action), owner);
            guint key = 0;
            GdkModifierType modifiers = static_cast<GdkModifierType>(0);
            switch (entries[i].action) {
            case WindowMenuAction::NewTerminalTab:
                key = GDK_KEY_T;
                modifiers = GDK_CONTROL_MASK;
                break;
            case WindowMenuAction::NewBrowserTab:
                key = GDK_KEY_T;
                modifiers = static_cast<GdkModifierType>(
                    GDK_CONTROL_MASK | GDK_SHIFT_MASK);
                break;
            case WindowMenuAction::NewWindow:
                key = GDK_KEY_W;
                modifiers = GDK_CONTROL_MASK;
                break;
            case WindowMenuAction::CloseWindow:
                key = GDK_KEY_Q;
                modifiers = GDK_CONTROL_MASK;
                break;
            case WindowMenuAction::CloseOtherWindows:
                key = GDK_KEY_X;
                modifiers = GDK_CONTROL_MASK;
                break;
            case WindowMenuAction::CloseChildWindows:
                key = GDK_KEY_X;
                modifiers = static_cast<GdkModifierType>(
                    GDK_CONTROL_MASK | GDK_SHIFT_MASK);
                break;
            case WindowMenuAction::CloseAllWindows:
                key = GDK_KEY_Q;
                modifiers = static_cast<GdkModifierType>(
                    GDK_CONTROL_MASK | GDK_SHIFT_MASK);
                break;
            case WindowMenuAction::HideBrowser:
                key = GDK_KEY_H;
                modifiers = static_cast<GdkModifierType>(
                    GDK_CONTROL_MASK | GDK_SHIFT_MASK);
                break;
            case WindowMenuAction::RestoreBrowser:
                key = GDK_KEY_O;
                modifiers = static_cast<GdkModifierType>(
                    GDK_CONTROL_MASK | GDK_SHIFT_MASK);
                break;
            case WindowMenuAction::Reload:
                key = GDK_KEY_R;
                modifiers = GDK_CONTROL_MASK;
                break;
            case WindowMenuAction::ZoomIn:
                key = GDK_KEY_plus;
                modifiers = static_cast<GdkModifierType>(
                    GDK_CONTROL_MASK | GDK_SHIFT_MASK);
                break;
            case WindowMenuAction::ZoomOut:
                key = GDK_KEY_minus;
                modifiers = GDK_CONTROL_MASK;
                break;
            case WindowMenuAction::ResetZoom:
                key = GDK_KEY_0;
                modifiers = GDK_CONTROL_MASK;
                break;
            case WindowMenuAction::Copy:
            case WindowMenuAction::Paste:
            case WindowMenuAction::SelectAll:
            case WindowMenuAction::ClearSelection:
            case WindowMenuAction::KeyboardShortcuts:
                break;
            }
            if (key && owner->accelerators)
                gtk_widget_add_accelerator(item, "activate",
                                           owner->accelerators, key, modifiers,
                                           GTK_ACCEL_VISIBLE);
        }
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    gtk_widget_show_all(menu);

    GtkWidget *button = gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(button), label);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(button), menu);
    return button;
}

static GtkWidget *initialize_window_ui(ClientWebWindow *owner,
                                       const gchar *title,
                                       GtkWidget *host_window)
{
    owner->embedded = host_window != nullptr;
    if (owner->embedded) {
        owner->window = host_window;
        owner->root = gtk_overlay_new();
        owner->content_overlay = owner->root;
        GtkWidget *titlebar = gtk_window_get_titlebar(GTK_WINDOW(host_window));
        if (titlebar && GTK_IS_HEADER_BAR(titlebar))
            owner->header_bar = titlebar;
    } else {
        owner->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        owner->root = owner->window;
        owner->content_overlay = gtk_overlay_new();
    }
    owner->notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(owner->notebook), TRUE);
    if (!owner->embedded)
        gtk_window_set_default_size(GTK_WINDOW(owner->window), 1120, 760);
    if (!owner->embedded)
        gtk_window_set_title(GTK_WINDOW(owner->window), title);
    if (!owner->embedded) {
    owner->accelerators = gtk_accel_group_new();
    gtk_window_add_accel_group(GTK_WINDOW(owner->window), owner->accelerators);

    owner->header_bar = gtk_header_bar_new();
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(owner->header_bar), TRUE);
    gtk_header_bar_set_title(GTK_HEADER_BAR(owner->header_bar), title);
    static const WindowMenuEntry file_entries[] = {
        {"New Terminal Tab", WindowMenuAction::NewTerminalTab},
        {"New Browser Tab", WindowMenuAction::NewBrowserTab},
        {"New Window", WindowMenuAction::NewWindow},
        {nullptr, WindowMenuAction::NewWindow, true},
        {"Close Window", WindowMenuAction::CloseWindow},
        {"Close Other Windows", WindowMenuAction::CloseOtherWindows},
        {"Close Child Windows", WindowMenuAction::CloseChildWindows},
        {"Close All Windows", WindowMenuAction::CloseAllWindows}
    };
    static const WindowMenuEntry edit_entries[] = {
        {"Copy", WindowMenuAction::Copy},
        {"Paste", WindowMenuAction::Paste},
        {nullptr, WindowMenuAction::Paste, true},
        {"Select All", WindowMenuAction::SelectAll},
        {"Clear Selection", WindowMenuAction::ClearSelection}
    };
    static const WindowMenuEntry view_entries[] = {
        {"Hide Browser", WindowMenuAction::HideBrowser},
        {"Restore Browser", WindowMenuAction::RestoreBrowser},
        {nullptr, WindowMenuAction::Reload, true},
        {"Reload Page", WindowMenuAction::Reload},
        {nullptr, WindowMenuAction::ZoomIn, true},
        {"Zoom In", WindowMenuAction::ZoomIn},
        {"Zoom Out", WindowMenuAction::ZoomOut},
        {"Reset Zoom", WindowMenuAction::ResetZoom}
    };
    static const WindowMenuEntry help_entries[] = {
        {"Keyboard Shortcuts", WindowMenuAction::KeyboardShortcuts}
    };
    GtkWidget *file_button = make_header_menu_button(
        owner, "File", file_entries, G_N_ELEMENTS(file_entries));
    GtkWidget *edit_button = make_header_menu_button(
        owner, "Edit", edit_entries, G_N_ELEMENTS(edit_entries));
    GtkWidget *view_button = make_header_menu_button(
        owner, "View", view_entries, G_N_ELEMENTS(view_entries));
    GtkWidget *help_button = make_header_menu_button(
        owner, "Help", help_entries, G_N_ELEMENTS(help_entries));
    gtk_header_bar_pack_start(GTK_HEADER_BAR(owner->header_bar), file_button);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(owner->header_bar), edit_button);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(owner->header_bar), view_button);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(owner->header_bar), help_button);
    add_titlebar_controls(owner);
    }
    if (owner->embedded) {
        gtk_container_add(GTK_CONTAINER(owner->content_overlay),
                          owner->notebook);
    } else {
        gtk_window_set_titlebar(GTK_WINDOW(owner->window), owner->header_bar);
        gtk_container_add(GTK_CONTAINER(owner->content_overlay),
                          owner->notebook);
        gtk_container_add(GTK_CONTAINER(owner->window),
                          owner->content_overlay);
    }
    if (owner->embedded)
        add_titlebar_controls(owner);
    add_fullscreen_controls(owner);
    g_signal_connect(owner->window, "window-state-event",
                     G_CALLBACK(on_window_state_changed), owner);

    g_signal_connect(owner->notebook, "switch-page",
                     G_CALLBACK(on_notebook_switch_page), owner);
    g_signal_connect(owner->embedded ? owner->root : owner->window,
                     "key-press-event",
                     G_CALLBACK(on_window_key_press), owner);
    g_signal_connect(owner->embedded ? owner->root : owner->window, "destroy",
                     G_CALLBACK(on_window_destroy), owner);
    return owner->root;
}

static GtkWidget *make_browser_page(ClientWeb *app)
{
    GtkWidget *page = gtk_overlay_new();
    if (!app->open_link_action) {
        app->open_link_action = g_simple_action_new("open-link-in-new-tab", nullptr);
        g_signal_connect(app->open_link_action, "activate",
                         G_CALLBACK(on_open_link_in_new_tab), app);
    }
    if (!app->open_link_window_action) {
        app->open_link_window_action =
            g_simple_action_new("open-link-in-new-window", nullptr);
        g_signal_connect(app->open_link_window_action, "activate",
                         G_CALLBACK(on_open_link_in_new_window), app);
    }
    if (!app->open_image_window_action) {
        app->open_image_window_action =
            g_simple_action_new("open-image-in-new-window", nullptr);
        g_signal_connect(app->open_image_window_action, "activate",
                         G_CALLBACK(on_open_image_in_new_window), app);
    }
    if (!app->open_private_link_action) {
        app->open_private_link_action =
            g_simple_action_new("open-link-in-private-window", nullptr);
        g_signal_connect(app->open_private_link_action, "activate",
                         G_CALLBACK(on_open_link_in_private_window), app);
    }
    if (!app->open_link_here_action) {
        app->open_link_here_action =
            g_simple_action_new("open-link-here", nullptr);
        g_signal_connect(app->open_link_here_action, "activate",
                         G_CALLBACK(on_open_link_here), app);
    }
    if (!app->copy_link_action) {
        app->copy_link_action = g_simple_action_new("copy-link-address", nullptr);
        g_signal_connect(app->copy_link_action, "activate",
                         G_CALLBACK(on_copy_link), app);
    }
    app->browser_notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(app->browser_notebook), TRUE);
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(app->browser_notebook), FALSE);
    gtk_container_add(GTK_CONTAINER(page), app->browser_notebook);
    app->address = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(app->address),
                                   "Enter a URL or search the web");
    gtk_entry_set_activates_default(GTK_ENTRY(app->address), TRUE);
    gtk_widget_set_halign(app->address, GTK_ALIGN_FILL);
    gtk_widget_set_valign(app->address, GTK_ALIGN_START);
    gtk_widget_set_margin_start(app->address, 14);
    gtk_widget_set_margin_end(app->address, 14);
    gtk_widget_set_margin_top(app->address, 12);
    gtk_overlay_add_overlay(GTK_OVERLAY(page), app->address);
    g_signal_connect(app->address, "key-press-event",
                     G_CALLBACK(on_web_view_key_press), app);
    g_signal_connect(app->address, "activate", G_CALLBACK(on_address_activate), app);
    gtk_widget_show_all(page);
    gtk_widget_hide(app->address);
    gtk_widget_set_no_show_all(app->address, TRUE);
    gtk_widget_hide(page);
    gtk_widget_set_no_show_all(page, TRUE);
    app->browser_page = page;
    g_signal_connect(app->browser_notebook, "switch-page",
                     G_CALLBACK(on_browser_switch_page), app);
    create_browser_subtab(app, nullptr, app->private_mode);
    return page;
}

static BrowserSubtab *find_browser_subtab(ClientWeb *app, GtkWidget *view)
{
    if (!app || !view)
        return nullptr;
    for (BrowserSubtab *subtab : app->browser_tabs) {
        if (subtab->web_view == view)
            return subtab;
    }
    return nullptr;
}

static BrowserSubtab *create_browser_subtab(ClientWeb *app, const gchar *uri,
                                             bool private_mode,
                                             GObject *web_request,
                                             GtkWidget *related_view)
{
    if (!app || !app->browser_notebook)
        return nullptr;
    private_mode = private_mode || app->private_window ||
                   app->private_mode_persistent;
    const std::string target_uri = uri ? uri : "";

    GtkWidget *view = nullptr;
    if (related_view && app->webkit->new_view_with_related_view) {
        view = app->webkit->new_view_with_related_view(related_view);
    } else if (private_mode) {
        void *context = private_context_for(app->owner);
        if (!context)
            return nullptr;
        view = app->webkit->new_view_with_context(context);
    } else {
        view = app->webkit->new_view();
    }
    if (!view)
        return nullptr;

    auto *subtab = new BrowserSubtab;
    subtab->owner = app;
    subtab->page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    subtab->web_view = view;
    subtab->private_mode = private_mode;
    subtab->tab_header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    subtab->tab_title = gtk_label_new("New Page");
    gtk_label_set_ellipsize(GTK_LABEL(subtab->tab_title), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(subtab->tab_title), 22);
    subtab->close_button = gtk_button_new_from_icon_name(
        "window-close-symbolic", GTK_ICON_SIZE_MENU);
    gtk_button_set_relief(GTK_BUTTON(subtab->close_button), GTK_RELIEF_NONE);
    gtk_widget_set_focus_on_click(subtab->close_button, FALSE);
    gtk_widget_set_tooltip_text(subtab->close_button, "Close browser tab");
    gtk_widget_set_size_request(subtab->close_button, 18, 18);
    gtk_box_pack_start(GTK_BOX(subtab->tab_header), subtab->tab_title,
                       TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(subtab->tab_header), subtab->close_button,
                     FALSE, FALSE, 0);
    g_signal_connect(subtab->close_button, "clicked",
                     G_CALLBACK(on_close_browser_tab), subtab);

    gtk_widget_set_hexpand(view, TRUE);
    gtk_widget_set_vexpand(view, TRUE);
    gtk_box_pack_start(GTK_BOX(subtab->page), view, TRUE, TRUE, 0);
    app->browser_tabs.push_back(subtab);
    const gint page_number = gtk_notebook_append_page(
        GTK_NOTEBOOK(app->browser_notebook), subtab->page,
        subtab->tab_header);
    gtk_widget_show_all(subtab->page);
    gtk_widget_show_all(subtab->tab_header);
    const bool show_tabs = app->browser_tabs.size() > 1;
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(app->browser_notebook), show_tabs);
    for (BrowserSubtab *item : app->browser_tabs)
        gtk_widget_set_visible(item->close_button, show_tabs);

    app->web_view = view;
    app->private_mode = private_mode;
    app->navigation_failed = false;
    app->requested_uri.clear();
    app->context_link_uri.clear();
    connect_web_view_signals(app);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(app->browser_notebook),
                                  page_number);

    if (!target_uri.empty()) {
        subtab->requested_uri = target_uri;
        app->requested_uri = target_uri;
        gtk_entry_set_text(GTK_ENTRY(app->address), target_uri.c_str());
        show_browser(app);
        gtk_widget_hide(app->address);
        app->address_visible = false;
        if (web_request && app->webkit->load_request)
            app->webkit->load_request(view, web_request);
        else
            app->webkit->load_uri(view, target_uri.c_str());
        gtk_widget_grab_focus(view);
    }
    return subtab;
}

static GtkWidget *on_web_view_create(GtkWidget *view, gpointer action,
                                     gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (!app || app->closing)
        return nullptr;
    if (app->webkit->navigation_action_is_user_gesture &&
        !app->webkit->navigation_action_is_user_gesture(action)) {
        if (debug_enabled())
            debug_log("ClientWeb debug: blocked an unrequested popup");
        return nullptr;
    }

    BrowserSubtab *source = find_browser_subtab(app, view);
    const bool private_mode = app->private_window ||
        app->private_mode_persistent ||
        (source ? source->private_mode : app->private_mode);
    BrowserSubtab *subtab = create_browser_subtab(
        app, nullptr, private_mode, nullptr, view);
    if (!subtab)
        return nullptr;

    gtk_widget_hide(subtab->web_view);
    g_signal_connect(subtab->web_view, "ready-to-show",
                     G_CALLBACK(+[](GtkWidget *web_view, gpointer data) {
                         auto *client = static_cast<ClientWeb *>(data);
                         gtk_widget_show(web_view);
                         if (client && !client->closing)
                             gtk_widget_grab_focus(web_view);
                     }), app);
    show_browser(app);
    return subtab->web_view;
}

static void on_browser_switch_page(GtkNotebook *, GtkWidget *page, guint,
                                   gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    BrowserSubtab *subtab = nullptr;
    for (BrowserSubtab *candidate : app->browser_tabs) {
        if (candidate->page == page) {
            subtab = candidate;
            break;
        }
    }
    if (!subtab)
        return;

    app->web_view = subtab->web_view;
    app->private_mode = subtab->private_mode;
    app->requested_uri = subtab->requested_uri;
    app->navigation_failed = subtab->navigation_failed;
    gboolean responsive = TRUE;
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(app->web_view),
                                     "is-web-process-responsive"))
        g_object_get(app->web_view, "is-web-process-responsive",
                     &responsive, nullptr);
    if (!responsive && !subtab->automatic_recovery_used &&
        !subtab->unresponsive_recovery_source_id) {
        app->web_process_unresponsive = true;
        set_download_status(
            app, "Web page is unresponsive; restarting shortly (F5 to retry).");
        subtab->unresponsive_recovery_source_id =
            g_timeout_add_seconds(3, auto_recover_unresponsive_web_view, subtab);
        if (!subtab->unresponsive_recovery_source_id)
            error_log("could not schedule automatic recovery for active tab=%u",
                      app->tab_id);
        else if (debug_enabled())
            debug_log("scheduled recovery after tab switch tab=%u source=%u",
                      app->tab_id, subtab->unresponsive_recovery_source_id);
    }
    set_terminal_private_palette(app, subtab->private_mode ||
                                      app->private_mode_persistent);
    app->context_link_uri.clear();
    const gchar *uri = app->webkit->get_uri(app->web_view);
    if (!uri || !*uri)
        uri = subtab->requested_uri.c_str();
    gtk_entry_set_text(GTK_ENTRY(app->address), uri ? uri : "");
    if (uri && *uri) {
        update_page_address_status(app, uri);
    } else if (app->page_address_status) {
        gtk_label_set_text(GTK_LABEL(app->page_address_status), "");
        gtk_widget_hide(app->page_address_status);
    }
    on_title_changed(G_OBJECT(app->web_view), nullptr, app);
}

static void on_close_browser_tab(GtkButton *, gpointer data)
{
    auto *subtab = static_cast<BrowserSubtab *>(data);
    ClientWeb *app = subtab ? subtab->owner : nullptr;
    if (!app || app->browser_tabs.size() <= 1)
        return;

    const gint page_number = gtk_notebook_page_num(
        GTK_NOTEBOOK(app->browser_notebook), subtab->page);
    auto it = std::find(app->browser_tabs.begin(), app->browser_tabs.end(),
                        subtab);
    if (it != app->browser_tabs.end())
        app->browser_tabs.erase(it);
    if (subtab->unresponsive_recovery_source_id) {
        g_source_remove(subtab->unresponsive_recovery_source_id);
        subtab->unresponsive_recovery_source_id = 0;
    }
    if (subtab->web_view) {
        g_signal_handlers_disconnect_by_data(subtab->web_view, app);
        app->webkit->stop_loading(subtab->web_view);
    }
    g_object_ref(subtab->page);
    g_object_ref(subtab->tab_header);
    if (page_number >= 0)
        gtk_notebook_remove_page(GTK_NOTEBOOK(app->browser_notebook),
                                 page_number);
    gtk_widget_destroy(subtab->page);
    gtk_widget_destroy(subtab->tab_header);
    g_object_unref(subtab->page);
    g_object_unref(subtab->tab_header);
    delete subtab;
    const bool show_tabs = app->browser_tabs.size() > 1;
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(app->browser_notebook), show_tabs);
    for (BrowserSubtab *item : app->browser_tabs)
        gtk_widget_set_visible(item->close_button, show_tabs);
    const gint current =
        gtk_notebook_get_current_page(GTK_NOTEBOOK(app->browser_notebook));
    if (current >= 0) {
        GtkWidget *current_page = gtk_notebook_get_nth_page(
            GTK_NOTEBOOK(app->browser_notebook), current);
        on_browser_switch_page(GTK_NOTEBOOK(app->browser_notebook),
                               current_page, current, app);
    }
}

static void prepare_bash_rc(ClientWeb *app, const gchar *shell)
{
    gchar *basename = g_path_get_basename(shell);
    const bool is_bash = g_strcmp0(basename, "bash") == 0;
    g_free(basename);
    const gchar *runtime = g_get_user_runtime_dir();
    if (!is_bash || !runtime || !*runtime)
        return;

    app->bash_rc_path = g_strdup_printf("%s/clientweb-bashrc-%u-%u-%u", runtime,
                                        static_cast<unsigned>(getpid()),
                                        app->owner->window_id, app->tab_id);
    static const gchar rc_contents[] =
        "if [ -r \"$HOME/.bashrc\" ]; then . \"$HOME/.bashrc\"; fi\n"
        "if [[ ${CLIENTWEB_PRIVATE_MODE:-0} == 1 ]]; then set +o history; fi\n"
        "url() {\n"
        "  if [[ $# -eq 0 ]]; then printf 'Usage: url [private] <address>\\n' >&2; return 2; fi\n"
        "  if [[ -o history ]]; then builtin history -d \"$HISTCMD\"; fi\n"
        "  if [[ \"${1-}\" == private ]]; then\n"
        "    shift\n"
        "    if [[ $# -eq 0 ]]; then printf 'Usage: url private <address>\\n' >&2; return 2; fi\n"
        "    command clientweb --private \"$*\"\n"
        "  else\n"
        "    command clientweb \"$*\"\n"
        "  fi\n"
        "}\n"
        "reload() { command clientweb --reload; }\n"
        "help() { command clientweb help; }\n"
        "hashfile() { command clientweb hash \"$@\"; }\n"
        "add() {\n"
        "  if [[ $# -eq 1 && \"$1\" == bookmark ]]; then command clientweb --bookmark-add\n"
        "  else printf 'Usage: add bookmark\\n' >&2; return 2; fi\n"
        "}\n"
        "bookmarks() { command clientweb bookmarks \"$@\"; }\n"
        "history() {\n"
        "  if [[ $# -eq 0 ]]; then command clientweb --history-list; return $?; fi\n"
        "  if [[ $# -eq 1 && \"$1\" =~ ^[0-9]+$ ]]; then\n"
        "    local website entry n candidate normalized website_key dump i\n"
        "    local -a matches=()\n"
        "    website=$(command clientweb --history-get \"$1\") || return $?\n"
        "    command clientweb --history-delete \"$1\" || return $?\n"
        "    dump=$(mktemp \"${XDG_RUNTIME_DIR:-/tmp}/clientweb-history.XXXXXX\") || return 1\n"
        "    HISTTIMEFORMAT= builtin history > \"$dump\"\n"
        "    while IFS= read -r line; do\n"
        "      read -r n entry <<< \"$line\"\n"
        "      case \"$entry\" in\n"
        "        \"url private \"*) candidate=${entry#url private } ;;\n"
        "        \"url \"*) candidate=${entry#url } ;;\n"
        "        \"clientweb --private \"*) candidate=${entry#clientweb --private } ;;\n"
        "        \"clientweb \"*) candidate=${entry#clientweb } ;;\n"
        "        *) continue ;;\n"
        "      esac\n"
        "      candidate=${candidate#\\\"}; candidate=${candidate%\\\"}\n"
        "      candidate=${candidate#\\'}; candidate=${candidate%\\'}\n"
        "      normalized=$(command clientweb --normalize-target \"$candidate\" 2>/dev/null) || continue\n"
        "      [[ \"$normalized\" == */ ]] && normalized=${normalized%/}\n"
        "      website_key=$website\n"
        "      [[ \"$website_key\" == */ ]] && website_key=${website_key%/}\n"
        "      if [[ \"$normalized\" == \"$website_key\" ]]; then matches+=(\"$n\"); fi\n"
        "    done < \"$dump\"\n"
        "    rm -f \"$dump\"\n"
        "    for ((i=${#matches[@]}-1; i>=0; i--)); do builtin history -d \"${matches[i]}\"; done\n"
        "    builtin history -w\n"
        "    return 0\n"
        "  fi\n"
        "  builtin history \"$@\"\n"
        "}\n"
        "clear() {\n"
        "  if [[ $# -eq 1 && \"$1\" == history ]]; then\n"
        "    builtin history -c\n"
        "    builtin history -w\n"
        "    command clientweb --history-clear\n"
        "    printf 'Website and Bash command history cleared.\\n'\n"
        "  else command clear \"$@\"; fi\n"
        "}\n"
        "back() { command clientweb --back; }\n"
        "forward() { command clientweb --forward; }\n"
        "private() {\n"
        "  if [[ $# -eq 0 ]]; then\n"
        "    if [[ -o history ]]; then builtin history -d \"$HISTCMD\"; fi\n"
        "    CLIENTWEB_PRIVATE_MODE=1; export CLIENTWEB_PRIVATE_MODE\n"
        "    set +o history\n"
        "    command clientweb --private-mode-on || return $?\n"
        "    printf 'Private mode is on for this pane.\\n'\n"
        "  elif [[ $# -eq 1 && \"$1\" == off ]]; then\n"
        "    command clientweb --private-mode-off || return $?\n"
        "    CLIENTWEB_PRIVATE_MODE=0; export CLIENTWEB_PRIVATE_MODE\n"
        "    set -o history\n"
        "    printf 'Private mode is off for this pane.\\n'\n"
        "  else printf 'Usage: private | private off\\n' >&2; return 2; fi\n"
        "}\n"
        "hide() { command clientweb --hide; }\n"
        "unhide() { command clientweb --unhide; }\n"
        "close() { command clientweb --close; }\n";
    GError *error = nullptr;
    if (!g_file_set_contents(app->bash_rc_path, rc_contents, -1, &error) ||
        g_chmod(app->bash_rc_path, 0600) != 0) {
        error_log("ClientWeb: could not prepare shell URL helpers: %s",
                  error ? error->message : "permission error");
        g_clear_error(&error);
        g_unlink(app->bash_rc_path);
        g_clear_pointer(&app->bash_rc_path, g_free);
    }
}

static GtkWidget *make_terminal_page(ClientWeb *app)
{
    app->terminal = vte_terminal_new();
    set_terminal_private_palette(app,
                                 app->private_mode ||
                                 app->private_mode_persistent);
    vte_terminal_set_scrollback_lines(VTE_TERMINAL(app->terminal), 10000);
    vte_terminal_set_cursor_blink_mode(VTE_TERMINAL(app->terminal),
                                      VTE_CURSOR_BLINK_ON);
    g_signal_connect(app->terminal, "key-press-event",
                     G_CALLBACK(on_terminal_key_press), app);
    g_signal_connect_after(app->terminal, "draw",
                           G_CALLBACK(draw_terminal_selection), app);
    g_signal_connect(app->terminal, "button-press-event",
                     G_CALLBACK(on_terminal_button_press), app);
    GtkTargetEntry drag_targets[] = {
        {const_cast<gchar *>("text/uri-list"), 0, 0}
    };
    gtk_drag_dest_set(app->terminal, GTK_DEST_DEFAULT_ALL, drag_targets,
                      G_N_ELEMENTS(drag_targets), GDK_ACTION_COPY);
    g_signal_connect(app->terminal, "drag-data-received",
                     G_CALLBACK(on_terminal_drag_data_received), app);
    g_signal_connect(app->terminal, "child-exited",
                     G_CALLBACK(on_terminal_child_exited), app);
    const gchar *shell = g_getenv("SHELL");
    if (!shell || !*shell)
        shell = "/bin/bash";
    gchar *argv[] = {const_cast<gchar *>(shell),
                     const_cast<gchar *>("--rcfile"),
                     app->bash_rc_path,
                     const_cast<gchar *>("-i"), nullptr};
    if (!app->bash_rc_path) {
        argv[1] = nullptr;
    }
    const gchar *old_path = g_getenv("PATH");
    std::string path = app->program_dir + ":" + (old_path ? old_path : "");
    gchar **envv = g_get_environ();
    envv = g_environ_unsetenv(envv, "CLIENTWEB_GTK_PLUG_ID");
    envv = g_environ_unsetenv(envv, "TERMINAL9_CLIENTWEB_EMBED");
    envv = g_environ_unsetenv(envv, "TERMINAL9_CLIENTWEB_APP");
    envv = g_environ_unsetenv(envv, "TERMINAL9_CLIENTWEB_URL");
    envv = g_environ_unsetenv(envv, "TERMINAL9_CLIENTWEB_PRIVATE");
    envv = g_environ_unsetenv(envv, "CLIENTWEB_INITIAL_URL");
    envv = g_environ_unsetenv(envv, "CLIENTWEB_INITIAL_PRIVATE");
    envv = g_environ_setenv(envv, "CLIENTWEB_SOCKET",
                            app->socket_path ? app->socket_path : "", TRUE);
    envv = g_environ_setenv(envv, "CLIENTWEB_PRIVATE_MODE",
                            app->private_mode ? "1" : "0", TRUE);
    envv = g_environ_setenv(envv, "PATH", path.c_str(), TRUE);
    vte_terminal_spawn_async(
        VTE_TERMINAL(app->terminal), VTE_PTY_DEFAULT, g_get_home_dir(),
        argv, envv, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, -1,
        nullptr, nullptr, nullptr);
    g_strfreev(envv);

    GtkWidget *terminal_page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    app->download_status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(app->download_status), 0.0);
    gtk_label_set_ellipsize(GTK_LABEL(app->download_status),
                            PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(app->download_status), 120);
    gtk_widget_set_halign(app->download_status, GTK_ALIGN_START);
    gtk_widget_set_margin_start(app->download_status, 8);
    gtk_widget_set_margin_end(app->download_status, 8);
    gtk_widget_set_margin_top(app->download_status, 3);
    gtk_widget_set_margin_bottom(app->download_status, 3);
    gtk_style_context_add_class(
        gtk_widget_get_style_context(app->download_status), "dim-label");
    gtk_widget_set_no_show_all(app->download_status, TRUE);
    gtk_widget_hide(app->download_status);

    app->page_address_status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(app->page_address_status), 0.0);
    gtk_label_set_single_line_mode(GTK_LABEL(app->page_address_status), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(app->page_address_status),
                            PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(app->page_address_status), 120);
    gtk_widget_set_hexpand(app->page_address_status, TRUE);
    gtk_widget_set_halign(app->page_address_status, GTK_ALIGN_FILL);
    gtk_widget_set_margin_start(app->page_address_status, 8);
    gtk_widget_set_margin_end(app->page_address_status, 8);
    gtk_widget_set_margin_top(app->page_address_status, 3);
    gtk_widget_set_margin_bottom(app->page_address_status, 3);
    gtk_style_context_add_class(
        gtk_widget_get_style_context(app->page_address_status), "dim-label");
    gtk_widget_set_no_show_all(app->page_address_status, TRUE);
    gtk_widget_hide(app->page_address_status);

    gtk_box_pack_start(GTK_BOX(terminal_page), app->terminal, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(terminal_page), app->download_status,
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(terminal_page), app->page_address_status,
                       FALSE, FALSE, 0);
    gtk_widget_show(app->terminal);
    return terminal_page;
}

static ClientWeb *find_tab(ClientWebWindow *owner, GtkWidget *page)
{
    for (ClientWeb *tab : owner->tabs) {
        if (tab->page == page)
            return tab;
    }
    return nullptr;
}

static void on_notebook_switch_page(GtkNotebook *notebook, GtkWidget *page,
                                    guint, gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    ClientWeb *tab = find_tab(owner, page);
    if (!tab)
        return;
    const gchar *title = gtk_label_get_text(GTK_LABEL(tab->tab_title));
    set_window_title(owner, title && *title ? title : "ClientWeb");
    (void)notebook;
}

static ClientWeb *create_tab(ClientWebWindow *owner, const gchar *uri,
                             bool private_mode)
{
    private_mode = private_mode || owner->private_window;
    auto *tab = new ClientWeb;
    tab->owner = owner;
    tab->private_window = owner->private_window;
    tab->window = owner->window;
    tab->webkit = owner->webkit;
    tab->program_dir = owner->program_dir;
    tab->tab_id = owner->next_tab_id++;
    tab->split = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    tab->page = tab->split;
    tab->tab_title = gtk_label_new("Terminal");
    gtk_label_set_ellipsize(GTK_LABEL(tab->tab_title), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(tab->tab_title), 26);
    tab->tab_header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    tab->tab_close_button = gtk_button_new_from_icon_name(
        "window-close-symbolic", GTK_ICON_SIZE_MENU);
    gtk_button_set_relief(GTK_BUTTON(tab->tab_close_button), GTK_RELIEF_NONE);
    gtk_widget_set_focus_on_click(tab->tab_close_button, FALSE);
    gtk_widget_set_tooltip_text(tab->tab_close_button, "Close tab");
    gtk_widget_set_size_request(tab->tab_close_button, 20, 20);
    gtk_box_pack_start(GTK_BOX(tab->tab_header), tab->tab_title, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(tab->tab_header), tab->tab_close_button,
                     FALSE, FALSE, 0);
    g_signal_connect(tab->tab_close_button, "clicked",
                     G_CALLBACK(on_close_tab_clicked), tab);

    if (!start_control_socket(tab))
        error_log("ClientWeb: shell-to-browser commands unavailable in tab %u.",
                  tab->tab_id);
    const gchar *shell = g_getenv("SHELL");
    prepare_bash_rc(tab, shell && *shell ? shell : "/bin/bash");
    GtkWidget *browser = make_browser_page(tab);
    bool private_ready = true;
    if (private_mode && !set_private_mode(tab, true, true)) {
        error_log("ClientWeb: could not create the private tab context.");
        private_ready = false;
    }
    GtkWidget *terminal = make_terminal_page(tab);
    gtk_paned_pack1(GTK_PANED(tab->split), terminal, TRUE, FALSE);
    gtk_paned_pack2(GTK_PANED(tab->split), browser, TRUE, FALSE);

    owner->tabs.push_back(tab);
    gtk_notebook_append_page(GTK_NOTEBOOK(owner->notebook), tab->page,
                             tab->tab_header);
    gtk_widget_show_all(tab->tab_header);
    gtk_notebook_set_current_page(
        GTK_NOTEBOOK(owner->notebook),
        gtk_notebook_page_num(GTK_NOTEBOOK(owner->notebook), tab->page));
    gtk_widget_show_all(tab->page);
    if (uri && private_ready) {
        gtk_entry_set_text(GTK_ENTRY(tab->address), uri);
        load_address(tab, private_mode);
        show_browser(tab);
        tab->focus_source_id = g_idle_add(focus_terminal, tab);
    } else if (uri) {
        vte_terminal_feed(VTE_TERMINAL(tab->terminal),
                          "ClientWeb: private context unavailable; link was not opened.\r\n",
                          -1);
        gtk_widget_grab_focus(tab->terminal);
    } else {
        gtk_widget_grab_focus(tab->terminal);
    }
    return tab;
}

static ClientWebWindow *create_child_window(ClientWeb *source,
                                             bool private_mode,
                                             const gchar *uri)
{
    if (!source || source->closing || source->owner->closing)
        return nullptr;

    auto *owner = new ClientWebWindow;
    owner->window_id = next_window_id++;
    owner->webkit = source->webkit;
    owner->parent = source->owner;
    owner->program_dir = source->owner->program_dir;
    owner->private_window = private_mode;
    owner->delete_when_closed = true;
    initialize_window_ui(owner, private_mode ? "Private - ClientWeb" :
                                               "ClientWeb");
    ++live_window_count;
    live_window_owners.push_back(owner);

    ClientWeb *tab = create_tab(owner, uri, private_mode);
    gtk_widget_show_all(owner->window);
    gtk_window_present(GTK_WINDOW(owner->window));
    if (tab && !tab->focus_source_id)
        tab->focus_source_id = g_idle_add(focus_terminal, tab);
    return owner;
}

static void destroy_window_owners(
    const std::vector<ClientWebWindow *> &owners)
{
    for (ClientWebWindow *owner : owners)
        if (owner && !owner->closing && owner->window)
            destroy_owner_window(owner);
}

static bool is_descendant_window(ClientWebWindow *candidate,
                                 ClientWebWindow *ancestor)
{
    for (ClientWebWindow *parent = candidate ? candidate->parent : nullptr;
         parent; parent = parent->parent)
        if (parent == ancestor)
            return true;
    return false;
}

static void close_all_windows()
{
    const std::vector<ClientWebWindow *> owners = live_window_owners;
    destroy_window_owners(owners);
}

static void close_other_windows(ClientWebWindow *current)
{
    std::vector<ClientWebWindow *> others;
    for (ClientWebWindow *owner : live_window_owners)
        if (owner != current)
            others.push_back(owner);
    destroy_window_owners(others);
}

static void close_child_windows(ClientWebWindow *parent)
{
    std::vector<ClientWebWindow *> children;
    for (ClientWebWindow *owner : live_window_owners)
        if (is_descendant_window(owner, parent))
            children.push_back(owner);
    destroy_window_owners(children);
}

static void open_new_window(ClientWeb *app)
{
    if (!app)
        return;
    const bool private_mode = app->owner->private_window ||
        app->private_window || app->private_mode ||
        app->private_mode_persistent;
    create_child_window(app, private_mode, nullptr);
}

static void open_new_terminal_tab(ClientWebWindow *owner)
{
    create_tab(owner, nullptr, owner->private_window);
}

static void open_new_browser_tab(ClientWeb *app)
{
    if (!app)
        return;
    create_browser_subtab(app, "about:blank",
                          app->private_window || app->private_mode ||
                          app->private_mode_persistent);
}

static std::string website_zoom_key(const gchar *uri)
{
    if (!uri || !*uri)
        return {};
    GError *error = nullptr;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, &error);
    if (!parsed) {
        g_clear_error(&error);
        return {};
    }
    const gchar *scheme = g_uri_get_scheme(parsed);
    const gchar *host = g_uri_get_host(parsed);
    if (!scheme || !host || !*host) {
        g_uri_unref(parsed);
        return {};
    }
    std::string key = scheme;
    std::transform(key.begin(), key.end(), key.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    key += "://";
    std::string lower_host = host;
    std::transform(lower_host.begin(), lower_host.end(), lower_host.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    key += lower_host;
    const gint port = g_uri_get_port(parsed);
    const bool default_port =
        (g_ascii_strcasecmp(scheme, "http") == 0 && port == 80) ||
        (g_ascii_strcasecmp(scheme, "https") == 0 && port == 443);
    if (port >= 0 && !default_port)
        key += ":" + std::to_string(port);
    g_uri_unref(parsed);
    return key;
}

static void apply_website_zoom(WebKitApi *webkit, GtkWidget *view,
                               const gchar *uri)
{
    if (!webkit || !view || !webkit->set_zoom_level)
        return;
    const std::string key = website_zoom_key(uri);
    const auto it = website_zoom_levels.find(key);
    const gdouble level = key.empty() || it == website_zoom_levels.end() ?
        1.0 : it->second;
    webkit->set_zoom_level(view, level);
}

static bool change_page_zoom(ClientWeb *app, int direction)
{
    if (!app || !app->web_view || !app->webkit->get_zoom_level ||
        !app->webkit->set_zoom_level)
        return false;
    if (direction == 0) {
        app->webkit->set_zoom_level(app->web_view, 1.0);
        const std::string key = website_zoom_key(
            app->webkit->get_uri(app->web_view));
        if (!key.empty())
            website_zoom_levels[key] = 1.0;
        return true;
    }

    gdouble level = app->webkit->get_zoom_level(app->web_view);
    if (!std::isfinite(level) || level <= 0.0)
        level = 1.0;
    level = std::round((level + direction * 0.1) * 10.0) / 10.0;
    level = std::clamp(level, 0.5, 3.0);
    app->webkit->set_zoom_level(app->web_view, level);
    const std::string key = website_zoom_key(
        app->webkit->get_uri(app->web_view));
    if (!key.empty())
        website_zoom_levels[key] = level;
    return true;
}

static bool handle_page_zoom_shortcut(ClientWeb *app, guint keyval,
                                      guint state)
{
    if (!app || !app->web_view)
        return false;
    const GdkModifierType modifiers = static_cast<GdkModifierType>(
        state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_MOD1_MASK));
    if (!(modifiers & GDK_CONTROL_MASK) || (modifiers & GDK_MOD1_MASK))
        return false;

    if (keyval == GDK_KEY_plus || keyval == GDK_KEY_equal ||
        keyval == GDK_KEY_KP_Add)
        return change_page_zoom(app, 1);
    if (keyval == GDK_KEY_minus || keyval == GDK_KEY_KP_Subtract)
        return change_page_zoom(app, -1);
    if (keyval == GDK_KEY_0 || keyval == GDK_KEY_KP_0)
        return change_page_zoom(app, 0);
    return false;
}

static gboolean on_web_view_key_press(GtkWidget *widget, GdkEventKey *event,
                                      gpointer data)
{
    auto *app = static_cast<ClientWeb *>(data);
    if (debug_enabled())
        debug_log("GTK browser key press delivered tab=%u focused=%d",
                  app->tab_id, gtk_widget_has_focus(widget));
    const bool control = (event->state & GDK_CONTROL_MASK) != 0;
    if (gtk_widget_get_visible(app->browser_page) &&
        (event->keyval == GDK_KEY_F5 ||
         (control && (event->keyval == GDK_KEY_r ||
                      event->keyval == GDK_KEY_R)))) {
        reload_web_view(app, app->web_view, "webview-key");
        return TRUE;
    }
    if (handle_page_zoom_shortcut(app, event->keyval, event->state))
        return TRUE;
    if (widget == app->address)
        return FALSE;
    if (ClientWebCefView *state = cef_view_state(widget)) {
        state->SendKey(event, true);
        return TRUE;
    }
    return FALSE;
}

static gboolean on_web_view_key_release(GtkWidget *widget, GdkEventKey *event,
                                        gpointer data)
{
    (void)data;
    if (ClientWebCefView *state = cef_view_state(widget)) {
        state->SendKey(event, false);
        return TRUE;
    }
    return FALSE;
}

static bool handle_window_shortcut(ClientWeb *app, guint keyval, guint state)
{
    if (!app || app->closing)
        return false;
    if (handle_page_zoom_shortcut(app, keyval, state))
        return true;
    const GdkModifierType modifiers = static_cast<GdkModifierType>(
        state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_MOD1_MASK));
    const guint key = gdk_keyval_to_upper(keyval);
    if (modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) {
        switch (key) {
        case GDK_KEY_T:
            open_new_browser_tab(app);
            return true;
        case GDK_KEY_Q:
            close_all_windows();
            return true;
        case GDK_KEY_X:
            close_child_windows(app->owner);
            return true;
        default:
            return false;
        }
    }
    if (modifiers != GDK_CONTROL_MASK)
        return false;

    switch (key) {
    case GDK_KEY_T:
        open_new_terminal_tab(app->owner);
        return true;
    case GDK_KEY_W:
        open_new_window(app);
        return true;
        case GDK_KEY_Q:
            destroy_owner_window(app->owner);
        return true;
    case GDK_KEY_X:
        close_other_windows(app->owner);
        return true;
    default:
        return false;
    }
}

static void on_window_menu_action(GtkMenuItem *item, gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    const gint encoded = GPOINTER_TO_INT(g_object_get_data(
        G_OBJECT(item), "clientweb-menu-action"));
    if (encoded <= 0)
        return;
    const auto action = static_cast<WindowMenuAction>(encoded - 1);
    ClientWeb *app = current_client_tab(owner);
    switch (action) {
    case WindowMenuAction::NewTerminalTab:
        open_new_terminal_tab(owner);
        break;
    case WindowMenuAction::NewBrowserTab:
        open_new_browser_tab(app);
        break;
    case WindowMenuAction::NewWindow:
        open_new_window(app);
        break;
    case WindowMenuAction::CloseWindow:
        destroy_owner_window(owner);
        break;
    case WindowMenuAction::CloseOtherWindows:
        close_other_windows(owner);
        break;
    case WindowMenuAction::CloseChildWindows:
        close_child_windows(owner);
        break;
    case WindowMenuAction::CloseAllWindows:
        close_all_windows();
        break;
    case WindowMenuAction::Copy:
        if (app)
            on_terminal_menu_copy(nullptr, app);
        break;
    case WindowMenuAction::Paste:
        if (app)
            on_terminal_menu_paste(nullptr, app);
        break;
    case WindowMenuAction::SelectAll:
        if (app)
            on_terminal_menu_select_all(nullptr, app);
        break;
    case WindowMenuAction::ClearSelection:
        if (app)
            on_terminal_menu_clear_selection(nullptr, app);
        break;
    case WindowMenuAction::HideBrowser:
        if (app)
            hide_browser_preserving_page(app);
        break;
    case WindowMenuAction::RestoreBrowser:
        if (app)
            unhide_browser_preserving_page(app);
        break;
    case WindowMenuAction::Reload:
        if (app && app->web_view)
            reload_web_view(app, app->web_view, "reload-menu");
        break;
    case WindowMenuAction::ZoomIn:
        change_page_zoom(app, 1);
        break;
    case WindowMenuAction::ZoomOut:
        change_page_zoom(app, -1);
        break;
    case WindowMenuAction::ResetZoom:
        change_page_zoom(app, 0);
        break;
    case WindowMenuAction::KeyboardShortcuts:
        on_show_keyboard_shortcuts(nullptr, owner);
        break;
    }
}

static ClientWebWindow *create_private_window(ClientWeb *source,
                                               const std::string &uri)
{
    return create_child_window(source, true, uri.c_str());
}

int main(int argc, char **argv)
{
    cef_main_args = CefMainArgs(argc, argv);
#ifdef GDK_WINDOWING_X11
    if (const gchar *socket_id = g_getenv("CLIENTWEB_GTK_PLUG_ID")) {
        gchar *end = nullptr;
        const guint64 parsed = g_ascii_strtoull(socket_id, &end, 10);
        if (!*socket_id || !end || *end || parsed == 0) {
            error_log("ClientWeb: invalid GtkSocket id.");
            return 2;
        }
        clientweb_embed_socket_id = static_cast<Window>(parsed);
    }
#endif
    gtk_init(&argc, &argv);
#ifdef GDK_WINDOWING_X11
    if (clientweb_embed_socket_id &&
        !GDK_IS_X11_DISPLAY(gdk_display_get_default())) {
        error_log("ClientWeb: GtkPlug embedding requires an X11 display.");
        return 2;
    }
#endif
    initialize_debug_log();
    if (debug_enabled())
        debug_log("ClientWeb: Chromium GPU acceleration %s",
                  g_getenv("CLIENTWEB_ENABLE_GPU") ? "enabled by environment" :
                  "disabled for stable off-screen rendering");

    const std::string app_program_dir = executable_directory();
    WebKitApi webkit;
    if (!load_webkit_api(&webkit, app_program_dir)) {
        error_log("ClientWeb could not initialize the Chromium Embedded Framework runtime.");
        if (webkit.library)
            dlclose(webkit.library);
        return 1;
    }

    auto *app = new ClientWebWindow;
    app->window_id = next_window_id++;
    ++live_window_count;
    live_window_owners.push_back(app);
    app->webkit = &webkit;
    initialize_window_ui(app, "ClientWeb");
    app->program_dir = app_program_dir;
    const gchar *initial_url = nullptr;
    bool private_mode = false;
    if (argc > 1) {
        initial_url = argv[1];
        if (g_strcmp0(argv[1], "--private") == 0 && argc > 2) {
            private_mode = true;
            initial_url = argv[2];
        }
    }
    app->private_window = private_mode;
    ClientWeb *first_tab = create_tab(app, initial_url, private_mode);
    gtk_widget_show_all(app->window);
    gtk_window_present(GTK_WINDOW(app->window));
    if (!first_tab->focus_source_id)
        first_tab->focus_source_id = g_idle_add(focus_terminal, first_tab);

    gtk_main();
    delete_closed_window_owners();
    delete app;
    if (cef_runtime_initialized) {
        CefShutdown();
        cef_runtime_initialized = false;
        cef_app = nullptr;
    }
    if (cef_profile_lock_fd >= 0) {
        close(cef_profile_lock_fd);
        cef_profile_lock_fd = -1;
    }
    if (debug_log_fd >= 0)
        close(debug_log_fd);
    if (webkit.library)
        dlclose(webkit.library);
    return 0;
}

namespace {

WebKitApi native_webkit;
bool native_webkit_loaded = false;
std::string native_program_dir;

void append_host_menu_item(GtkWidget *menu, ClientWebWindow *owner,
                           const Terminal9NativeHostV1 *host,
                           GtkWidget *window, const gchar *label,
                           WindowMenuAction action, const gchar *shortcut = nullptr)
{
    GtkWidget *item = gtk_menu_item_new_with_label(label);
    g_object_set_data(G_OBJECT(item), "clientweb-menu-action",
                      GINT_TO_POINTER(static_cast<gint>(action) + 1));
    g_signal_connect(item, "activate", G_CALLBACK(on_window_menu_action), owner);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    if (shortcut && host->add_accelerator)
        host->add_accelerator(window, item, shortcut);
    gtk_widget_show(item);
}

void add_clientweb_host_menu(const Terminal9NativeHostV1 *host,
                             GtkWidget *window, ClientWebWindow *owner)
{
    GtkWidget *file = host->add_menu(window, "file", "_File");
    GtkWidget *edit = host->add_menu(window, "edit", "_Edit");
    GtkWidget *terminal = host->add_menu(window, "terminal", "_Terminal");
    GtkWidget *view = host->add_menu(window, "view", "_View");
    GtkWidget *help = host->add_menu(window, "help", "_Help");
    if (file) {
        append_host_menu_item(file, owner, host, window, "New ClientWeb _Window",
                              WindowMenuAction::NewWindow, "<Control>w");
        append_host_menu_item(file, owner, host, window, "New _Browser Tab",
                              WindowMenuAction::NewBrowserTab,
                              "<Control><Shift>t");
        gtk_menu_shell_append(GTK_MENU_SHELL(file),
                              gtk_separator_menu_item_new());
        append_host_menu_item(file, owner, host, window, "_Close Window",
                              WindowMenuAction::CloseWindow, "<Control>q");
        append_host_menu_item(file, owner, host, window, "Close _Other Windows",
                              WindowMenuAction::CloseOtherWindows, "<Control>x");
        append_host_menu_item(file, owner, host, window, "Close Child Windows",
                              WindowMenuAction::CloseChildWindows,
                              "<Control><Shift>x");
        append_host_menu_item(file, owner, host, window, "Close _All Windows",
                              WindowMenuAction::CloseAllWindows,
                              "<Control><Shift>q");
    }
    if (edit) {
        append_host_menu_item(edit, owner, host, window, "_Copy",
                              WindowMenuAction::Copy, "<Control><Shift>c");
        append_host_menu_item(edit, owner, host, window, "_Paste",
                              WindowMenuAction::Paste, "<Control><Shift>v");
        append_host_menu_item(edit, owner, host, window, "Select _All",
                              WindowMenuAction::SelectAll, "<Control><Shift>a");
        append_host_menu_item(edit, owner, host, window, "Clear Selection",
                              WindowMenuAction::ClearSelection, "Escape");
    }
    if (terminal)
        append_host_menu_item(terminal, owner, host, window, "New Terminal _Tab",
                          WindowMenuAction::NewTerminalTab, "<Control>t");
    if (view) {
        append_host_menu_item(view, owner, host, window, "_Hide Browser",
                              WindowMenuAction::HideBrowser,
                              "<Control><Shift>h");
        append_host_menu_item(view, owner, host, window, "_Restore Browser",
                              WindowMenuAction::RestoreBrowser,
                              "<Control><Shift>o");
        gtk_menu_shell_append(GTK_MENU_SHELL(view),
                              gtk_separator_menu_item_new());
        append_host_menu_item(view, owner, host, window, "_Reload Page",
                              WindowMenuAction::Reload, "F5");
        append_host_menu_item(view, owner, host, window, "Zoom _In",
                              WindowMenuAction::ZoomIn, "<Control>plus");
        append_host_menu_item(view, owner, host, window, "Zoom _Out",
                              WindowMenuAction::ZoomOut, "<Control>minus");
        append_host_menu_item(view, owner, host, window, "_Reset Zoom",
                              WindowMenuAction::ResetZoom, "<Control>0");
    }
    if (help)
        append_host_menu_item(help, owner, host, window,
                              "ClientWeb Keyboard Shortcuts",
                              WindowMenuAction::KeyboardShortcuts);
}

GtkWidget *create_native_window_widget(const Terminal9NativeHostV1 *host,
                                       GtkWidget *window,
                                       const gchar *initial_target,
                                       gboolean private_mode,
                                       gpointer *instance_data,
                                       GError **error)
{
    if (!host || !window || !GTK_IS_WINDOW(window)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "Terminal9 supplied an invalid plugin window.");
        return nullptr;
    }
    if (!native_webkit_loaded) {
        initialize_debug_log();
        if (!load_webkit_api(&native_webkit,
                             native_program_dir.empty() ?
                                 executable_directory() : native_program_dir)) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                "ClientWeb could not initialize the Chromium runtime.");
            return nullptr;
        }
        native_webkit_loaded = true;
    }

    auto *owner = new ClientWebWindow;
    owner->window_id = next_window_id++;
    owner->webkit = &native_webkit;
    owner->native_host = host;
    owner->program_dir = native_program_dir;
    owner->private_window = private_mode;
    owner->delete_when_closed = false;
    owner->embedded = true;
    owner->window = window;
    ++live_window_count;
    live_window_owners.push_back(owner);
    GtkWidget *root = initialize_window_ui(owner, "ClientWeb", owner->window);
    if (!root) {
        live_window_owners.erase(std::remove(live_window_owners.begin(),
            live_window_owners.end(), owner), live_window_owners.end());
        if (live_window_count > 0)
            --live_window_count;
        delete owner;
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "Could not create the ClientWeb pane widget.");
        return nullptr;
    }
    add_clientweb_host_menu(host, window, owner);
    host->set_window_title(window, "ClientWeb");

    const gchar *initial_uri = initial_target && *initial_target
        ? initial_target : "about:blank";
    ClientWeb *tab = create_tab(owner, initial_uri, private_mode);
    if (!tab) {
        gtk_widget_destroy(root);
        delete owner;
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "Could not create the initial ClientWeb tab.");
        return nullptr;
    }
    gtk_widget_show_all(root);
    if (instance_data)
        *instance_data = owner;
    return root;
}

void destroy_native_window_widget(GtkWidget *, gpointer data)
{
    auto *owner = static_cast<ClientWebWindow *>(data);
    if (!owner)
        return;
    if (!owner->closing)
        destroy_owner_window(owner);
    delete owner;
}

const Terminal9NativePluginV1 native_plugin {
    TERMINAL9_NATIVE_PLUGIN_ABI_VERSION,
    sizeof(Terminal9NativePluginV1),
    "clientweb-2.0",
    "terminal9-CLIentweb 2.0",
    create_native_window_widget,
    destroy_native_window_widget
};

} // namespace

extern "C" G_MODULE_EXPORT const Terminal9NativePluginV1 *
terminal9_native_plugin_init_v1(const Terminal9NativeHostV1 *host)
{
    if (!host || host->abi_version != TERMINAL9_NATIVE_PLUGIN_ABI_VERSION ||
        host->struct_size < sizeof(Terminal9NativeHostV1) ||
        !host->set_window_title || !host->close_window || !host->add_menu ||
        !host->add_accelerator)
        return nullptr;

    native_plugin_mode = true;
    Dl_info module_info {};
    if (dladdr(reinterpret_cast<void *>(&create_native_window_widget),
               &module_info) && module_info.dli_fname) {
        g_autofree gchar *directory = g_path_get_dirname(module_info.dli_fname);
        native_program_dir = directory ? directory : "";
    } else if (const gchar *root = g_getenv("CLIENTWEB_PLUGIN_ROOT")) {
        native_program_dir = root;
    }
    return &native_plugin;
}
