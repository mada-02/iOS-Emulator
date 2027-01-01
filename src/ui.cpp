#include "ui.h"

#include "common.h"
#include "datafolder.h"
#include "ipa.h"
#include "library.h"
#include "engine.h"
#include "firmware.h"
#include "keymap.h"
#include "session.h"
#include "skin.h"
#include "snapshot.h"
#include "theme.h"

#include "imgui.h"
#include "imgui_internal.h"   // GetKeyData and IsGamepadKey, for the controller's analog keys
#include "imgui_impl_opengl3.h"
#include "imgui_impl_win32.h"
#include "imgui_stdlib.h"
#include "../third_party/qemu-ios/qemu-ios-ui.h"

#include <GL/gl.h>
#include <shellapi.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <cmath>
#include <ctime>
#include <functional>
#include <memory>
#include <set>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

// ---- Settings --------------------------------------------------------------------------------

// What the keyboard does while a device is on screen.
enum class KeyboardMode {
    Shortcuts,   // the hardware shortcuts
    Typing,      // what you type goes to iOS; the shortcuts take Ctrl
    Controls,    // keys hold fingers on the screen (keymap.h); the shortcuts take Ctrl
};
const char *const kKeyboardModes[] = {"Shortcuts", "Typing", "Controls"};   // by KeyboardMode

// The app's preferences, kept in <home>\settings.json (HomeDir).
struct Settings {
    bool internet = true;      // new sessions start with guest internet on
    bool webProxy = true;      // ...and HTTPS through the web proxy (proxy.h)
    bool headphones = false;   // route sound to the headphone jack
    bool muted = false;
    bool smooth = true;        // smooth scaling of the screen (off: sharp pixels)
    bool fullscreenBar = true; // moving the mouse in fullscreen brings up the bar of buttons
    bool tilt = true;          // arrow keys tilt the device
    KeyboardMode keyboard = KeyboardMode::Typing;
    KeyboardMode beforeControls = KeyboardMode::Typing;   // the mode F2 goes back to
    bool showControls = true;  // faint labels show where the controls are, in Controls mode
    bool devTools = false;     // the developer tools show beside a running device
    std::string selected;      // the device selected last
    std::string dataFolder;    // where the user put the data (DataDir reads it from the file); empty: the default

    static fs::path File() { return HomeDir() / "settings.json"; }

    static KeyboardMode ModeNamed(const std::string &name, KeyboardMode otherwise) {
        for (int mode = 0; mode < int(std::size(kKeyboardModes)); mode++)
            if (name == kKeyboardModes[mode])
                return KeyboardMode(mode);
        return otherwise;
    }

    void SetKeyboard(KeyboardMode mode) {
        if (keyboard != KeyboardMode::Controls)
            beforeControls = keyboard;
        keyboard = mode;
    }

    void Load() {
        try {
            Json j = Json::parse(LoadFile(File()));
            internet = j.value("internet", internet);
            webProxy = j.value("webProxy", webProxy);
            headphones = j.value("headphones", headphones);
            muted = j.value("muted", muted);
            smooth = j.value("smooth", smooth);
            fullscreenBar = j.value("fullscreenBar", fullscreenBar);
            tilt = j.value("tilt", tilt);
            const KeyboardMode old = j.value("sendKeys", false) ? KeyboardMode::Typing : keyboard;   // before the modes
            keyboard = ModeNamed(j.value("keyboard", ""), old);
            beforeControls = ModeNamed(j.value("beforeControls", ""), beforeControls);
            showControls = j.value("showControls", showControls);
            devTools = j.value("devTools", devTools);
            selected = j.value("selected", selected);
            dataFolder = j.value("dataFolder", dataFolder);
        } catch (...) {
            // first start, or an unreadable file: keep the defaults
        }
    }

    void Save() const {
        Json j = {{"internet", internet},
                  {"webProxy", webProxy},
                  {"headphones", headphones},
                  {"muted", muted},
                  {"smooth", smooth},
                  {"fullscreenBar", fullscreenBar},
                  {"tilt", tilt},
                  {"keyboard", kKeyboardModes[int(keyboard)]},
                  {"beforeControls", kKeyboardModes[int(beforeControls)]},
                  {"showControls", showControls},
                  {"devTools", devTools},
                  {"selected", selected},
                  {"dataFolder", dataFolder}};
        fs::create_directories(HomeDir());
        SaveFile(File(), j.dump(2));
    }

    bool ShortcutsTakeCtrl() const { return keyboard != KeyboardMode::Shortcuts; }

    // The keys of a hardware shortcut, as shown in tooltips: "H", or "Ctrl+H" when the keys do something else.
    std::string Shortcut(const char *keys) const { return (ShortcutsTakeCtrl() ? "Ctrl+" : "") + std::string(keys); }
};

// ---- Motion ----------------------------------------------------------------------------------

// What the accelerometer feels, in the guest's portrait axes (x right, y up, z toward you, m/s^2; at
// rest it points away from the ground). In portrait the device lies flat, face up. In landscape it
// stands on its side with Home on the right, so iOS turns the apps that support it. Turning back to
// portrait stands it upright for a second (iOS keeps its last orientation while a device lies flat).
// The arrow keys lean it, as LightTouch does: each lowers that edge, as shown, up to 35 degrees,
// easing there and back.
class Motion {
public:
    // Returns true when there's a new sample to send.
    bool Step(Orientation orientation, bool left, bool right, bool up, bool down, double acceleration[3]) {
        const uint64_t now = NowNs();
        const double dt = last_ ? std::min((now - last_) / 1e9, 0.1) : 0.0;
        last_ = now;

        // Which way is up for the device at rest.
        if (orientation == Orientation::Portrait && orientation_ == Orientation::Landscape)
            uprightUntil_ = now + 1'000'000'000;
        orientation_ = orientation;
        double base[3] = {0, 0, 1};                      // flat, face up
        if (orientation == Orientation::Landscape)
            base[0] = 1, base[2] = 0;                    // on its side, Home on the right
        else if (now < uprightUntil_)
            base[1] = 1, base[2] = 0;                    // upright

        // The arrows as shown, in the device's own directions: in landscape its top is on the left.
        if (orientation == Orientation::Landscape) {
            const bool shownLeft = left, shownRight = right, shownUp = up, shownDown = down;
            left = shownDown, right = shownUp, up = shownLeft, down = shownRight;
        }
        const double maxAngle = 35.0 * 3.14159265 / 180, reach = 150.0 * 3.14159265 / 180 * dt;
        const double rollTo = (int(right) - int(left)) * maxAngle, pitchTo = (int(down) - int(up)) * maxAngle;
        auto approach = [&](double from, double to) {
            return std::abs(to - from) <= reach ? to : from + std::copysign(reach, to - from);
        };
        const double roll = approach(roll_, rollTo), pitch = approach(pitch_, pitchTo);
        const bool moving = roll != roll_ || pitch != pitch_ || roll != 0 || pitch != 0;
        roll_ = roll;
        pitch_ = pitch;

        // Lean the base: rolling turns it about the device's y axis, pitching about its x axis.
        const double g = 9.80665;
        const double x1 = base[0] * std::cos(roll) - base[2] * std::sin(roll);
        const double z1 = base[0] * std::sin(roll) + base[2] * std::cos(roll);
        acceleration[0] = g * x1;
        acceleration[1] = g * (base[1] * std::cos(pitch) + z1 * std::sin(pitch));
        acceleration[2] = g * (-base[1] * std::sin(pitch) + z1 * std::cos(pitch));

        // Send while it moves (one last sample once it's back at rest), when its base changes, and
        // every second while it isn't lying flat (the worker holds a sample; this covers one sent
        // before iOS was up).
        const bool flat = base[2] == 1;
        const bool changed = base[0] != base_[0] || base[1] != base_[1] || base[2] != base_[2];
        const bool refresh = !flat && now - sent_ > 1'000'000'000;
        std::copy(base, base + 3, base_);
        const bool send = moving || wasMoving_ || changed || refresh;
        wasMoving_ = moving;
        if (send)
            sent_ = now;
        return send;
    }

private:
    Orientation orientation_ = Orientation::Portrait;
    double base_[3] = {0, 0, 1};
    double roll_ = 0, pitch_ = 0;
    uint64_t last_ = 0, sent_ = 0, uprightUntil_ = 0;
    bool wasMoving_ = false;
};

// ---- Screen textures -------------------------------------------------------------------------

struct Texture {
    GLuint id = 0;
    int width = 0, height = 0;

    void Upload(const std::vector<uint8_t> &bgra, int w, int h, bool smooth) {
        if (!id)
            glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        const GLint filter = smooth ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        if (w != width || h != height) {
            // GL_RGB drops the guest's alpha channel, which isn't meaningful (iOS 3.x leaves it at 0):
            // kept, it would make the screen transparent, showing the bezel through it.
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, bgra.data());
            width = w;
            height = h;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, bgra.data());
        }
    }

    void Release() {
        if (id)
            glDeleteTextures(1, &id);
        *this = {};
    }
};

// ---- Small UI helpers ------------------------------------------------------------------------

const char *const kWebProxyTip =
    "HTTPS goes through a proxy on this computer, which speaks the old encryption iOS knows to iOS and modern "
    "encryption to websites. Most of today's websites need it on these iOS versions. Off, iOS connects to "
    "websites itself.";

// A popup of ours is open, so the keys belong to it rather than to iOS.
bool AnyPopupOpen() { return ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel); }

// The iOS-Emulator folder in one of the user's folders (Pictures, Videos), or `fallback` in the
// app's data folder when Windows doesn't know it. Created if it's missing.
fs::path UserFolder(REFKNOWNFOLDERID folder, const char *fallback) {
    PWSTR path = nullptr;
    fs::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(folder, 0, nullptr, &path)))
        dir = fs::path(path) / "iOS-Emulator";
    CoTaskMemFree(path);
    if (dir.empty())
        dir = DataDir() / fallback;
    fs::create_directories(dir);
    return dir;
}

// A file name for something saved from a device now: "iPod 2024-05-01 14.03.22.png".
std::wstring StampedName(const Device &device, const char *extension) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[64];
    snprintf(stamp, sizeof stamp, " %04d-%02d-%02d %02d.%02d.%02d.%s", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
             t.wSecond, extension);
    return Widen(device.name + stamp);
}

void OpenAppLog();   // below, with the window

// ---- The app ---------------------------------------------------------------------------------

// A finger on the screen, as shown. Each has a fixed id, because the engine follows fingers by id:
// the mouse, its Alt mirror, the rest of its Shift row, then every finger of every control.
struct Finger {
    int id;
    ImVec2 at;
};
constexpr int kSwipeRow = 4;         // fingers in a Shift + drag: the mouse's and three more
constexpr float kSwipeGap = 0.08f;   // between them, as a share of the screen's width
constexpr int kMouseFinger = 1, kAltFinger = 2, kSwipeFinger = 3, kFirstKeyFinger = kSwipeFinger + kSwipeRow - 1;
int KeyFinger(int control, int finger) { return kFirstKeyFinger + control * kMaxFingers + finger; }

// A control with keys held. `keys` has bit i set for its key i, from the moment that key is pressed
// in Controls mode until it comes up, so a key that was already down doesn't count, even on a joystick
// that another key is holding.
struct HeldControl {
    int control;
    unsigned keys;
    ImVec2 at;             // where its first finger is, as shown; only a joystick's moves
    bool landed = false;   // that finger has had its first frame down
};

class App {
public:
    App() {
        settings_.Load();
        Reload();
        if (!MissingDataDir().empty())
            error_ = "The data folder " + PathText(MissingDataDir()) + " can't be reached, so its devices aren't listed. Connect its drive and "
                     "start the app again, or choose another folder in Settings.";
    }

    ~App() {
        for (auto &[id, texture] : textures_)
            texture.Release();
    }

    void Frame();
    void RequestClose();
    void DropFiles(const std::vector<fs::path> &files);
    void StartSelected() {
        if (Device *device = Selected())
            StartDevice(*device);
    }
    bool Finished() const { return finished_; }
    bool Busy() const { return !sessions_.empty() || animating_ || g_moving; }   // something on screen keeps changing
    // Shows Add Device: from the start, or one kind of device ("iPad"), or one model's versions ("iPad2,1").
    void ShowAddDevice(const std::string &product = "") {
        page_ = Page::AddDevice;
        family_ = product;
        choosingVersion_ = false;
        if (product.find(',') != std::string::npos)
            ChooseProduct(product);
    }
    void ShowSettings() { page_ = Page::Settings; }     // for tests
    void ShowHelp() { page_ = Page::Help; }             // for tests
    void AskDataFolder(const fs::path &folder);
    bool Fullscreen() const { return fullscreen_; }    // the window should cover its monitor
    void EnterFullscreen() {                           // shows the selected device fullscreen, if it runs
        fullscreen_ = true;
        controlsShownAt_ = ImGui::GetTime();
    }
    void SetLandscape() {                              // turns the selected device (for tests)
        if (Device *device = Selected())
            orientations_[device->id] = Orientation::Landscape;
    }
    void ShowDevTools(bool show) { settings_.devTools = show; }   // for tests: not saved
    void ShowEditor() {                                // for tests: as open on the selected device
        if (Device *device = Selected()) {
            editing_ = true;
            heldDevice_ = device->id;
        }
    }
    void ShowSaveStates() {                            // for tests: the selected device's list
        if (Device *device = Selected())
            OpenSlots(*device);
    }
    void AskQuickLoad() {                              // for tests: as F9 does
        if (Device *device = Selected())
            AskLoad(*device, kQuickSlot);
    }
    void QuickSave() {                                 // for tests: as F5 does
        Device *device = Selected();
        if (Session *session = device ? SessionFor(*device) : nullptr)
            SaveSlot(*session, kQuickSlot);
    }

private:
    enum class Page { Device, AddDevice, Settings, Help };
    enum class Ask { Nothing, Rename, Erase, Delete };   // an alert about a device

    void Reload();
    Device *Selected();
    Session *SessionFor(const Device &device);
    SessionOptions NewSessionOptions() const;
    void StartDevice(const Device &device);
    void Launch(const Device &device, const SessionOptions &options);
    void UpdateSessions();

    void MenuBar(Session *shown);
    void Toolbar();
    void Banner(std::string &text, bool bad);
    void Sidebar();
    void WelcomePage();
    void StopDevice(Session &session);
    void TogglePause(Session &session);
    void OpenFolder(const fs::path &folder);
    void AskAbout(const Device &device, Ask what);
    void DeviceAlerts();
    void DevicePage(Device &device);
    void StoppedDeviceView(Device &device);
    void RunningDeviceView(Device &device, Session &session);
    void DeviceView(Device &device, Session *session, ImVec2 area);
    void DevToolsTab(ImVec2 at, float height);
    ImVec2 ScreenSize(Session &session, bool &turned);
    void DrawScreen(Session &session, ImVec2 origin, ImVec2 size, Orientation orientation);
    void ScreenTouch(Session &session, ImVec2 origin, ImVec2 size, Orientation orientation, bool turned);
    void KeyFingers(Session &session, const Layout &layout, float aspect, std::vector<Finger> &fingers);
    void SendFingers(Session &session, std::vector<Finger> fingers, Orientation orientation, bool turned);
    void WatchHeldInput(Session *shown);
    void ReleaseHeldInput();
    void FullscreenView(Session &session);
    void FullscreenControls(Session &session);
    void DeviceBar(Session &session);
    void KeyboardRow(Session &session);
    void KeyboardBadge();
    void ToggleControlsMode();
    void ControlEditor(const Device &device, Layout &layout, ImVec2 origin, ImVec2 size);
    void ControlPopup(const Device &device, std::vector<Control> &controls);
    void AddControl(const Device &device, ControlType type);
    void SaveKeymap(const Device &device);
    void HardwareKeys(Session &session);
    void SendKeys(Session &session);
    void SaveScreenshot(Session &session);
    void ToggleRecording(Session &session);
    void Rotate(const Device &device);
    Orientation OrientationOf(const Device &device) {
        auto found = orientations_.find(device.id);
        return found != orientations_.end() ? found->second : Orientation::Portrait;
    }
    void SettingsPage();
    void PickDataFolder();
    void UseDataFolder(const fs::path &folder);
    void DataFolderAlerts();
    void HelpPage();
    void AddDevicePage();
    void PreparationProgress();
    void FamilyPicker();
    void DeviceGrid();
    void LightTouchImports();
    void VersionPicker();
    void ChooseProduct(const std::string &productType);
    void DeveloperPanel(Device &device, Session &session);
    void DevRequest(Session &session, Json command, std::function<void(const Json &)> onSuccess);
    void DevListFiles(const std::string &id, const std::string &path);
    void DevListApps(const std::string &id);
    void InstallDropped(Session &session, const fs::path &file, bool package);
    void ClosingOverlay();
    void ForceOffOverlay();

    void SaveStateKeys(Device *device, Session *session);
    void SaveSlot(Session &session, const std::string &name);
    void SaveStatePopup(Session &session);
    void OpenSlots(const Device &device);
    void CloseSlots();
    const Texture &SlotPicture(const SaveState &slot);
    void SlotRow(const Device &device, const SaveState &slot, bool &changed);
    void SaveStatesPopup();
    void AskLoad(const Device &device, const std::string &name);
    void ConfirmLoadPopup();
    void LoadSlot(const Device &device, const SaveState &slot);
    void InterruptedLoadPopup();
    void SaveStateOverlays();
    void ShowToast(const std::string &text);
    void Toast();

    Settings settings_;
    std::vector<Device> devices_;
    Page page_ = Page::Device;
    std::map<std::string, std::unique_ptr<Session>> sessions_;   // running devices by id
    std::map<std::string, Texture> textures_;
    std::string error_, notice_;
    bool closing_ = false, finished_ = false;
    std::string forceOffId_;   // the device whose "Force power off?" alert is showing, if any
    Ask ask_ = Ask::Nothing;   // the alert that's showing about...
    std::string askDevice_;    // ...this device
    fs::path newDataFolder_;   // the data folder the user picked, while its alert is showing
    std::unique_ptr<DataMove> dataMove_;                 // moving the data to a new folder
    bool animating_ = false;                             // this frame shows motion, so the next must follow at once

    // Input state for the device on screen.
    bool touching_ = false, twoFingers_ = false, swipeRow_ = false;
    std::map<int, ImVec2> fingers_;                      // what iOS has down: finger id -> panel position
    std::vector<HeldControl> heldControls_;              // oldest press first
    std::set<int> heldButtons_;                          // held from the keyboard
    std::set<int> ignoredButtons_;                       // released for the user: their keys must come up first
    Motion motion_;
    std::map<std::string, Orientation> orientations_;    // turned devices, by id (each start is portrait)
    std::string typeText_, renameText_;
    float slide_ = 0;                                    // how far a stopped device's slider is pushed (0 to 1)
    float slideFrom_ = 0;                                // where on the knob the mouse took it (x)

    // What the input above was held for (WatchHeldInput).
    std::string heldDevice_;
    KeyboardMode heldMode_ = KeyboardMode::Shortcuts;
    Orientation heldOrientation_ = Orientation::Portrait;
    bool heldEditing_ = false;

    // Key-to-touch mapping: each running device's keymap, and the editor's state.
    std::map<std::string, Keymap> keymaps_;              // by id, loaded when the device starts
    bool editing_ = false;                               // the editor is showing
    bool editorPopup_ = false;                           // its popup is open, so keys don't reach iOS
    bool openPopup_ = false;                             // open it on the next frame
    bool askingKey_ = false;                             // it's waiting for a key
    int keySlot_ = 0;                                    // ...for this one of the control's keys (Control::Key)
    std::string keyRefusal_;                             // why it turned down the last key pressed
    bool newControl_ = false;                            // just added, and goes again if it gets no key
    int chosenControl_ = -1;                             // the control it's for
    int resizingControl_ = -1;                           // the joystick whose rim is being dragged

    // Fullscreen: only the selected device's screen, with controls that show while the mouse moves.
    bool fullscreen_ = false;
    double controlsShownAt_ = 0;   // ImGui::GetTime() of the last mouse activity

    // Save states (snapshot.h).
    bool openSavePopup_ = false;                         // open the Save popup on this frame
    std::string slotsFor_;                               // the device whose list is open, if any
    std::vector<SaveState> slots_;                       // ...and its slots
    std::map<std::string, Texture> slotPictures_;        // their thumbnails, while the list is open
    std::string slotName_, renamingSlot_;                // the name being typed; the slot being renamed
    SaveState askLoad_;                                  // the slot waiting for "Load" (an empty name: none)
    std::string askLoadDevice_;                          // ...and its device
    std::set<std::string> interrupted_;                  // devices whose load was cut short (InterruptedLoad)
    std::string toast_;                                  // a short message over everything
    double toastUntil_ = 0;

    // The Add Device page: iPhone, iPod touch or iPad, then the model, then its versions on a wheel.
    std::unique_ptr<Preparation> preparation_;
    std::string family_;                                 // "iPhone", "iPod" or "iPad"; empty: not chosen yet
    bool choosingVersion_ = false;                       // past the models
    Drum drum_;                                          // the version wheel
    std::string chosenProduct_ = "iPod3,1", chosenFirmware_ = "n18ap-8C148";
    std::string newName_;
    bool jailbreak_ = true;
    fs::path localIpsw_;

    // The developer panel's state, per device (kept while the app runs).
    struct DevPanel {
        int busy = 0;                    // requests waiting for an answer
        std::string message;             // the last error
        Json info;                       // lockdown's values
        std::string path = "/";          // the Files tab's folder
        Json files = Json::array();
        std::string target, newName;     // the item being renamed or deleted
        Json apps = Json::array();
        // Each tab loads itself when first shown, retrying every few seconds while iOS is still
        // connecting over USB. A tab is loaded once a request for it has succeeded.
        bool infoLoaded = false, filesLoaded = false, appsLoaded = false;
        double nextTry = 0;
        bool TimeToLoad(bool loaded) {
            if (loaded || busy > 0 || ImGui::GetTime() < nextTry)
                return false;
            nextTry = ImGui::GetTime() + 4;
            return true;
        }
        std::string installStatus;
        int drops = 0;                   // files dropped on the window, still installing
        std::string terminal, command;
        bool scrollTerminal = false;
        bool syslogOn = false;
        std::string filter;
        bool forwardOn = false;
        int port = 2222;
    };
    std::map<std::string, DevPanel> devPanels_;
};

void App::Reload() {
    devices_ = ListDevices();
    if (settings_.selected.empty() && !devices_.empty())
        settings_.selected = devices_[0].id;
    for (const auto &device : devices_)
        if (!InterruptedLoad(device).empty())
            interrupted_.insert(device.id);
}

Device *App::Selected() {
    for (auto &device : devices_)
        if (device.id == settings_.selected)
            return &device;
    return nullptr;
}

Session *App::SessionFor(const Device &device) {
    auto found = sessions_.find(device.id);
    return found != sessions_.end() ? found->second.get() : nullptr;
}

SessionOptions App::NewSessionOptions() const {
    SessionOptions options;
    options.internet = settings_.internet;
    options.webProxy = settings_.webProxy;
    options.headphones = settings_.headphones;
    options.muted = settings_.muted;
    options.saveSnapshots = true;   // save states always work
    return options;
}

void App::StartDevice(const Device &device) {
    if (!InterruptedLoad(device).empty())
        interrupted_.insert(device.id);   // it can't start: InterruptedLoadPopup says why
    else
        Launch(device, NewSessionOptions());
}

void App::Launch(const Device &device, const SessionOptions &options) {
    try {
        sessions_[device.id] = std::make_unique<Session>(device, options);
        keymaps_[device.id] = Keymap::Load(device.KeymapFile());
        error_.clear();
    } catch (const std::exception &e) {
        error_ = std::string("Couldn't start ") + device.name + ": " + e.what();
    }
}

void App::UpdateSessions() {
    for (auto it = sessions_.begin(); it != sessions_.end();) {
        Session &session = *it->second;
        session.Update();
        if (!session.recordingSaved.empty())
            notice_ = "Saved " + session.recordingSaved;
        if (!session.recordingError.empty())
            error_ = session.GetDevice().name + ": the recording failed. " + session.recordingError;
        session.recordingSaved.clear();
        session.recordingError.clear();
        if (devPanels_[it->first].drops > 0 && !session.progress.empty())
            notice_ = session.GetDevice().name + ": " + session.progress;
        if (session.Exited()) {
            if (!session.ExitedCleanly())
                error_ = session.GetDevice().name + ": " + session.ExitMessage();
            if (!InterruptedLoad(session.GetDevice()).empty())
                interrupted_.insert(it->first);
            textures_[it->first].Release();
            textures_.erase(it->first);
            orientations_.erase(it->first);   // it starts upright next time
            keymaps_.erase(it->first);
            it = sessions_.erase(it);
        } else {
            ++it;
        }
    }
    if (closing_ && sessions_.empty())
        finished_ = true;
}

void App::RequestClose() {
    if (dataMove_)
        return;   // its alert can cancel it
    if (sessions_.empty()) {
        finished_ = true;
        return;
    }
    closing_ = true;   // shut every device down cleanly first
    for (auto &[id, session] : sessions_)
        session->Stop();
}

void App::Frame() {
    UpdateSessions();
    animating_ = g_moving = false;

    // Fullscreen shows the device on screen: F11 toggles it, Esc leaves it, and it ends with the device.
    Device *shownDevice = page_ == Page::Device ? Selected() : nullptr;
    Session *shown = shownDevice ? SessionFor(*shownDevice) : nullptr;
    if (ImGui::IsKeyPressed(ImGuiKey_F11, false) && !fullscreen_) {
        if (!editorPopup_)
            EnterFullscreen();
    } else if (ImGui::IsKeyPressed(ImGuiKey_F11, false) || (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !AnyPopupOpen())) {
        fullscreen_ = false;
    }
    if (!shown || closing_)
        fullscreen_ = false;
    if (fullscreen_)
        editing_ = false;   // its buttons are under the device

    // F2 turns Controls mode on and off while a device is on screen.
    if (shown && ImGui::IsKeyPressed(ImGuiKey_F2, false) && !ImGui::GetIO().WantTextInput && !editorPopup_)
        ToggleControlsMode();
    SaveStateKeys(shownDevice, shown);
    WatchHeldInput(shown);

    if (fullscreen_) {
        FullscreenView(*shown);
        SaveStateOverlays();
        Toast();
        return;
    }

    MenuBar(shown);
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("main", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();

    Sidebar();
    ImGui::SameLine(0, 0);
    ImGui::BeginChild("content", ImVec2(0, 0), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    Toolbar();
    Banner(error_, true);
    Banner(notice_, false);
    const ImVec2 at = ImGui::GetCursorScreenPos(), left = ImGui::GetContentRegionAvail();
    Pinstripes(ImGui::GetWindowDrawList(), at, ImVec2(at.x + left.x, at.y + left.y));
    if (page_ == Page::Settings)
        SettingsPage();
    else if (page_ == Page::Help)
        HelpPage();
    else if (page_ == Page::AddDevice)
        AddDevicePage();
    else if (Device *device = Selected())
        DevicePage(*device);
    else
        WelcomePage();
    ImGui::EndChild();

    if (closing_)
        ClosingOverlay();
    else if (dataMove_ || !newDataFolder_.empty())
        DataFolderAlerts();
    else if (!forceOffId_.empty())
        ForceOffOverlay();
    else if (ask_ != Ask::Nothing)
        DeviceAlerts();
    else
        SaveStateOverlays();
    ImGui::End();
    Toast();
}

// ---- The frame around the pages --------------------------------------------------------------

// A page's body: padded, scrolling, and no wider than reads well (0: as wide as the window).
void BeginPage(const char *id, float widest = 0) {
    const ImGuiStyle &style = ImGui::GetStyle();
    const float spare = widest > 0 ? (ImGui::GetContentRegionAvail().x - widest) / 2 : 0;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::max(spare, style.WindowPadding.x), style.WindowPadding.y));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
}

void EndPage() { ImGui::EndChild(); }

// Asks iOS to shut down, or, while it's already doing that, whether to force the device off.
void App::StopDevice(Session &session) {
    if (session.Stopping())
        forceOffId_ = session.GetDevice().id;
    else
        session.Stop();
}

void App::OpenFolder(const fs::path &folder) { ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

void App::MenuBar(Session *shown) {
    if (!ImGui::BeginMainMenuBar())
        return;
    Device *device = Selected();
    Session *session = device ? SessionFor(*device) : nullptr;
    const bool ready = shown && (shown->state == "running" || shown->state == "paused") && !shown->saving;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Add a Device..."))
            ShowAddDevice();
        if (ImGui::MenuItem("Settings"))
            page_ = Page::Settings;
        if (ImGui::MenuItem("Open the Data Folder"))
            OpenFolder(DataDir());
        ImGui::Separator();
        if (ImGui::MenuItem("Exit"))
            RequestClose();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Machine")) {
        if (session ? ImGui::MenuItem(session->Stopping() ? "Force Power Off..." : "Shut Down") : ImGui::MenuItem("Start", nullptr, false, device)) {
            page_ = Page::Device;
            session ? StopDevice(*session) : StartDevice(*device);
        }
        if (ImGui::MenuItem("Pause", nullptr, shown && shown->paused, ready))
            TogglePause(*shown);
        ImGui::Separator();
        if (ImGui::MenuItem("Save State...", settings_.Shortcut("F5").c_str(), false, ready))
            openSavePopup_ = true;
        if (ImGui::MenuItem("Load State...", settings_.Shortcut("F9").c_str(), false, device))
            OpenSlots(*device);
        ImGui::Separator();
        if (ImGui::MenuItem("Take a Screenshot", nullptr, false, ready))
            SaveScreenshot(*shown);
        if (ImGui::MenuItem("Record the Screen", nullptr, shown && shown->recording, ready))
            ToggleRecording(*shown);
        ImGui::Separator();
        if (ImGui::MenuItem("Rename...", nullptr, false, device && !session))
            AskAbout(*device, Ask::Rename);
        if (ImGui::MenuItem("Erase...", nullptr, false, device && !session))
            AskAbout(*device, Ask::Erase);
        if (ImGui::MenuItem("Delete...", nullptr, false, device && !session))
            AskAbout(*device, Ask::Delete);
        if (ImGui::MenuItem("Show Its Folder", nullptr, false, device))
            OpenFolder(device->dir);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Rotate", settings_.Shortcut("R").c_str(), false, shown))
            Rotate(shown->GetDevice());
        if (ImGui::MenuItem("Fullscreen", "F11", false, shown))
            EnterFullscreen();
        if (ImGui::MenuItem("Developer Tools", nullptr, settings_.devTools)) {
            settings_.devTools = !settings_.devTools;
            settings_.Save();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        if (ImGui::MenuItem("Controls and Shortcuts"))
            page_ = Page::Help;
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

// The colour icons over the page. The ones after the line act on the device selected in the sidebar.
void App::Toolbar() {
    Device *device = Selected();
    Session *session = device ? SessionFor(*device) : nullptr;
    BeginToolbar();
    if (ToolbarButton("new", "New", "Add a device: pick a model and an iOS version."))
        ShowAddDevice();
    if (ToolbarButton("settings", "Settings", "Internet, sound, keyboard and the data folder."))
        page_ = Page::Settings;
    ToolbarSeparator();
    if (!session) {
        if (ToolbarButton("start", "Start", device ? "Start " + device->name + "." : "Add a device first.", device)) {
            page_ = Page::Device;
            StartDevice(*device);
        }
    } else if (session->Stopping()) {
        if (ToolbarButton("stop", "Power Off", "It's shutting down. If it's stuck, click to force the device off."))
            StopDevice(*session);
    } else if (ToolbarButton("stop", "Shut Down", "iOS stops cleanly, like sliding to power off.")) {
        StopDevice(*session);
    }
    if (ToolbarButton("states", "States", "Save states: carry on from a moment saved earlier (" + settings_.Shortcut("F9") + " loads the quick save).", device))
        OpenSlots(*device);
    if (ToolbarButton("folder", "Folder", "Show the device's folder.", device))
        OpenFolder(device->dir);
    EndToolbar();
}

// A message across the page, until it's dismissed. Nothing when `text` is empty.
void App::Banner(std::string &text, bool bad) {
    if (text.empty())
        return;
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const float em = ImGui::GetFontSize(), width = ImGui::GetContentRegionAvail().x, button = ButtonWidth("Dismiss");
    const float wrap = std::max(em * 8, width - button - em * 3.2f);
    const ImVec2 start = ImGui::GetCursorScreenPos(), size = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
    const float height = std::floor(size.y + em * 0.9f);
    const ImVec2 end(start.x + width, start.y + height);
    GradientRect(draw, start, end, bad ? IM_COL32(255, 236, 232, 255) : IM_COL32(255, 253, 222, 255), bad ? IM_COL32(255, 214, 207, 255) : IM_COL32(255, 246, 184, 255));
    draw->AddLine(ImVec2(start.x, end.y - 1), ImVec2(end.x, end.y - 1), IM_COL32(150, 140, 110, 255));
    draw->AddCircleFilled(ImVec2(start.x + em, start.y + height / 2), em * 0.32f, ImGui::GetColorU32(bad ? kBad : kGood));
    draw->AddText(ImGui::GetFont(), em, ImVec2(start.x + em * 1.8f, start.y + em * 0.42f), ImGui::GetColorU32(kInk), text.c_str(), nullptr, wrap);
    ImGui::SetCursorScreenPos(ImVec2(end.x - button - em * 0.4f, start.y + (height - em * 1.15f) / 2));
    ImGui::PushID(bad);
    const bool dismissed = SmallButton("Dismiss");
    ImGui::PopID();
    EndBar(start, width, height);
    if (dismissed)
        text.clear();
}

// A device with its lock screen (skin.h), fitted into `area` at `at`.
void DrawDevice(ImDrawList *draw, const std::string &board, const std::string &version, ImVec2 at, ImVec2 area, const std::string &slider = "") {
    Skin *skin = Skin::For(board);
    if (!skin)
        return;
    const SkinLayout layout = skin->Fit(at, area, Orientation::Portrait);
    skin->Draw(draw, layout, [](int) { return false; }, -1, false);
    DrawLockScreen(draw, layout.screenMin, layout.screenMax, version, slider);
    skin->DrawGlare(draw, layout);
}

std::string StateText(const Session *session) {
    if (!session)
        return "Powered off";
    if (session->saving)
        return "Saving";
    const std::string &state = session->state;
    return state == "running" ? "Running" : state == "paused" ? "Paused" : state == "stopping" ? "Shutting down" : state == "loading" ? "Loading" : "Starting";
}

// The devices, as VirtualBox lists its machines: a picture, the name, what it runs and its state.
void App::Sidebar() {
    const float em = ImGui::GetFontSize(), width = std::floor(em * 16);   // about 270 pixels at 100% scaling
    ImGui::BeginChild("sidebar", ImVec2(width, 0));
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImVec2 corner = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    draw->AddRectFilled(corner, ImVec2(corner.x + size.x, corner.y + size.y), IM_COL32(186, 190, 197, 255));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    for (const auto &device : devices_) {
        ImGui::PushID(device.id.c_str());
        const bool selected = device.id == settings_.selected;
        const Session *session = SessionFor(device);
        const float height = std::floor(em * 4.1f);
        if (ImGui::InvisibleButton("row", ImVec2(ImGui::GetContentRegionAvail().x, height))) {
            settings_.selected = device.id;
            page_ = Page::Device;
            settings_.Save();
        }
        const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
        if (selected) {   // brighter while its page is the one showing
            const bool here = page_ == Page::Device;
            GradientRect(draw, min, max, here ? IM_COL32(128, 204, 255, 255) : IM_COL32(156, 190, 218, 255), here ? IM_COL32(46, 158, 242, 255) : IM_COL32(118, 160, 196, 255));
            draw->AddLine(min, ImVec2(max.x, min.y), here ? IM_COL32(190, 230, 255, 255) : IM_COL32(190, 212, 230, 255));
        } else if (ImGui::IsItemHovered()) {
            draw->AddRectFilled(min, max, IM_COL32(255, 255, 255, 60));
        }
        draw->AddLine(ImVec2(min.x, max.y - 1), ImVec2(max.x, max.y - 1), selected ? IM_COL32(24, 104, 176, 255) : IM_COL32(164, 169, 178, 255));

        DrawDevice(draw, device.board, device.Version(), ImVec2(min.x + em * 0.3f, min.y + em * 0.25f), ImVec2(em * 3.0f, height - em * 0.5f));
        const ImU32 ink = selected ? IM_COL32_WHITE : IM_COL32(32, 36, 44, 255), faint = selected ? IM_COL32(236, 246, 255, 255) : IM_COL32(74, 80, 92, 255);
        const ImU32 emboss = selected ? IM_COL32(0, 60, 120, 130) : 0;
        const float x = min.x + em * 3.6f, detailSize = std::floor(em * 0.88f);
        draw->PushClipRect(min, ImVec2(max.x - em * 0.4f, max.y), true);
        PutText(draw, g_boldFont, em, ImVec2(x, min.y + em * 0.45f), ink, device.name, emboss, true);
        PutText(draw, nullptr, detailSize, ImVec2(x, min.y + em * 1.6f), faint, device.Product() + ", iOS " + device.Version());
        PutText(draw, nullptr, detailSize, ImVec2(x + em * 1.0f, min.y + em * 2.7f), faint, StateText(session));
        draw->PopClipRect();
        const ImVec2 mark(x + em * 0.36f, min.y + em * 2.7f + detailSize * 0.52f);   // a green arrow, or a red square when it's off
        const float r = em * 0.32f;
        if (session)
            draw->AddTriangleFilled(ImVec2(mark.x - r, mark.y - r * 1.1f), ImVec2(mark.x + r * 1.1f, mark.y), ImVec2(mark.x - r, mark.y + r * 1.1f),
                                    session->state == "running" ? IM_COL32(60, 150, 10, 255) : IM_COL32(230, 140, 10, 255));
        else
            draw->AddRectFilled(ImVec2(mark.x - r * 0.9f, mark.y - r * 0.9f), ImVec2(mark.x + r * 0.9f, mark.y + r * 0.9f), IM_COL32(196, 44, 32, 255), 2);
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    if (devices_.empty()) {
        ImGui::Dummy(ImVec2(0, em * 0.5f));
        CenterRow(ImGui::CalcTextSize("No devices yet").x);
        DimText("No devices yet");
    }
    draw->AddLine(ImVec2(corner.x + size.x - 1, corner.y), ImVec2(corner.x + size.x - 1, corner.y + size.y), IM_COL32(128, 134, 144, 255));
    ImGui::EndChild();
}

// What the window says while the library is empty.
void App::WelcomePage() {
    NavBar("iOS Emulator");
    BeginPage("welcome");
    const float em = ImGui::GetFontSize(), width = ImGui::GetContentRegionAvail().x, height = ImGui::GetContentRegionAvail().y;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float art = std::min(width * 0.45f, height * 0.75f);   // three generations, side by side
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const float right = at.x + width - art;
    DrawDevice(draw, "m68ap", "1.0", ImVec2(right, at.y + art * 0.22f), ImVec2(art * 0.42f, art * 0.72f));
    DrawDevice(draw, "n78ap", "9.3.5", ImVec2(right + art * 0.58f, at.y + art * 0.22f), ImVec2(art * 0.42f, art * 0.74f));
    DrawDevice(draw, "n90ap", "4.2.1", ImVec2(right + art * 0.22f, at.y + art * 0.04f), ImVec2(art * 0.56f, art * 0.96f));
    ImGui::BeginChild("text", ImVec2(width - art - em, 0));
    ImGui::PushFont(g_boldFont, ImGui::GetStyle().FontSizeBase * 1.4f);
    ImGui::TextWrapped("Welcome to iOS Emulator!");
    ImGui::PopFont();
    ImGui::Spacing();
    ImGui::TextWrapped("The left part of the window will list your devices. It's empty now, because you haven't added any.");
    ImGui::Spacing();
    ImGui::TextWrapped("To add one, choose an iPhone, iPod touch or iPad and a version of iOS. Its firmware is downloaded from Apple and prepared for you, "
                       "with Cydia if you like.");
    ImGui::Spacing();
    if (Button("Add a Device", ImVec2(em * 14, em * 2.6f), Look::Primary))
        ShowAddDevice();
    ImGui::EndChild();
    EndPage();
}

// ---- The selected device ---------------------------------------------------------------------

void App::DevicePage(Device &device) {
    Session *session = SessionFor(device);
    std::string detail = device.Product() + ", iOS " + device.Version() + (device.Jailbroken() ? ", jailbroken" : "");
    if (session) {
        detail += "  \xE2\x80\xA2  " + StateText(session);
        if (session->recording) {
            const int seconds = int((NowNs() - session->recordingSince) / 1'000'000'000);
            char time[32];
            snprintf(time, sizeof time, ", recording %d:%02d", seconds / 60, seconds % 60);
            detail += time;
        }
    }
    NavBar(device.name, detail);
    if (session)
        RunningDeviceView(device, *session);
    else
        StoppedDeviceView(device);
}

// A stopped device: its picture at its lock screen, where sliding to start (or the Sleep/Wake button)
// starts it, and beside it Start, what it is, how it will start, and what can be done with it.
void App::StoppedDeviceView(Device &device) {
    BeginPage("stopped");
    const float em = ImGui::GetFontSize(), width = ImGui::GetContentRegionAvail().x;
    ImGui::BeginChild("art", ImVec2(std::floor(width * 0.48f), 0), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    DeviceView(device, nullptr, ImGui::GetContentRegionAvail());
    ImGui::EndChild();
    ImGui::SameLine(0, em);

    ImGui::BeginChild("details");
    if (Button("Start", ImVec2(ImGui::GetContentRegionAvail().x, em * 2.7f), Look::Primary))
        StartDevice(device);
    Tooltip("Or slide the slider on the device, or press its Sleep/Wake button.");
    ImGui::Spacing();
    if (device.Dirty()) {
        BeginCard("dirty");
        WrappedText("Last time, this device stopped without shutting iOS down. iOS will check its storage as it starts.", kWarn);
        EndList();
    }
    Heading("General");
    BeginList("general");
    if (LinkRow("Name", device.name, "Rename this device."))
        AskAbout(device, Ask::Rename);
    InfoRow("Model", device.Product());
    InfoRow("Software", "iOS " + device.Version() + " (" + device.build + ")");
    InfoRow("Jailbroken", device.Jailbroken() ? "Yes, with Cydia" : "No");
    EndList();
    Heading("When a device starts");
    BeginList("session");
    bool changed = SwitchRow("Internet", settings_.internet, "iOS can reach the internet through your connection.");
    changed |= SwitchRow("Web proxy", settings_.webProxy, kWebProxyTip);
    bool sound = !settings_.muted;
    if (SwitchRow("Sound", sound)) {
        settings_.muted = !sound;
        changed = true;
    }
    EndList();
    Footer("These are for every device, and you can switch them while one runs.");
    if (changed)
        settings_.Save();
    Heading("Manage");
    BeginList("manage");
    if (LinkRow("Save states", "", "Carry on from a saved state (" + settings_.Shortcut("F9") + " loads the quick save)."))
        OpenSlots(device);
    if (LinkRow("Erase", "", "Back to the freshly prepared system: deletes apps, settings and files added since, and its save states."))
        AskAbout(device, Ask::Erase);
    if (LinkRow("Delete this device", "", "Deletes the device and everything on it.", true))
        AskAbout(device, Ask::Delete);
    EndList();
    ImGui::EndChild();
    EndPage();
}

void App::AskAbout(const Device &device, Ask what) {
    ask_ = what;
    askDevice_ = device.id;
    renameText_ = device.name;
}

// The alerts behind Rename, Erase and Delete.
void App::DeviceAlerts() {
    const auto found = std::find_if(devices_.begin(), devices_.end(), [&](const Device &d) { return d.id == askDevice_; });
    if (found == devices_.end() || SessionFor(*found)) {
        ask_ = Ask::Nothing;
        return;
    }
    Device &device = *found;
    const char *title = ask_ == Ask::Rename ? "Rename Device" : ask_ == Ask::Erase ? "Erase Device?" : "Delete Device?";
    if (!ImGui::IsPopupOpen(title))
        ImGui::OpenPopup(title);
    if (!BeginAlert(title))
        return;
    bool ok = false;
    if (ask_ == Ask::Rename) {
        ok = AlertInput("##name", renameText_);
    } else if (ask_ == Ask::Erase) {
        AlertText("Everything added to " + device.name + " since it was prepared is removed, and so are its save states.");
    } else {
        AlertText(device.name + " and all of its data will be deleted.");
    }
    const Look look = ask_ == Ask::Rename ? Look::Primary : Look::Danger;
    const int clicked = AlertButtons({{"Cancel", Look::Glass}, {ask_ == Ask::Rename ? "Rename" : ask_ == Ask::Erase ? "Erase" : "Delete", look}});
    ok |= clicked == 1;
    if (ok || clicked == 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
        const Ask what = ask_;
        ask_ = Ask::Nothing;
        try {
            if (ok && what == Ask::Rename) {
                RenameDevice(device, renameText_);
            } else if (ok && what == Ask::Erase) {
                EraseDevice(device);
                notice_ = device.name + " was erased.";
            } else if (ok) {
                DeleteDevice(device);
                settings_.selected.clear();
                Reload();   // `device` no longer exists after this
            }
        } catch (const std::exception &e) {
            error_ = e.what();
        }
    }
    EndAlert();
}

// A running device: its picture with the live screen, the keyboard's row under it, and the developer
// tools beside it when they're shown (the tab at the device's right edge shows and hides them). The
// black bar along the bottom has everything else.
void App::RunningDeviceView(Device &device, Session &session) {
    const ImVec2 bar(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + ImGui::GetContentRegionAvail().y - BottomBarHeight());
    ImGui::BeginChild("running", ImVec2(0, -BottomBarHeight()), ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float avail = ImGui::GetContentRegionAvail().x, em = ImGui::GetFontSize();
    const float column = settings_.devTools ? std::max(avail * 0.46f, em * 25) : avail;
    ImGui::BeginChild("device", ImVec2(column, 0), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float tab = em * 1.6f, controls = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 area(ImGui::GetContentRegionAvail().x - tab - 6, ImGui::GetContentRegionAvail().y - controls);
    DeviceView(device, &session, area);
    DevToolsTab(ImVec2(origin.x + area.x + 6, origin.y), area.y);
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + area.y + ImGui::GetStyle().ItemSpacing.y));
    KeyboardRow(session);
    ImGui::EndChild();
    if (settings_.devTools) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(1, 1, 1, 1));
        ImGui::BeginChild("developer", ImVec2(0, 0), ImGuiChildFlags_Borders);
        ImGui::PopStyleColor();
        DeveloperPanel(device, session);
        ImGui::EndChild();
    }
    ImGui::EndChild();
    ImGui::SetCursorScreenPos(bar);
    DeviceBar(session);
    HardwareKeys(session);
}

// The developer tools' tab: a slim, tall button at `at`, centred in `height`.
void App::DevToolsTab(ImVec2 at, float height) {
    const float width = ImGui::GetFontSize() * 1.6f, tall = std::min(height, ImGui::GetFontSize() * 7);
    const ImVec2 min(at.x, at.y + (height - tall) / 2);
    ImGui::SetCursorScreenPos(min);
    const char *arrow = settings_.devTools ? icon::kRight : icon::kLeft;
    const std::string label = g_icons ? std::string(icon::kCode) + "\n" + arrow + "##devtools" : settings_.devTools ? ">##devtools" : "<##devtools";
    if (Button(label.c_str(), ImVec2(width, tall))) {
        settings_.devTools = !settings_.devTools;
        settings_.Save();
    }
    Tooltip(settings_.devTools ? "Hide the developer tools" : "Show the developer tools: device info, files, apps, terminal, logs and SSH");
}

// Fits a rectangle of `aspect` (width over height) into the area at `origin`, centred.
void FitRect(ImVec2 origin, ImVec2 area, float aspect, ImVec2 &min, ImVec2 &max) {
    const float width = std::min(area.x, area.y * aspect), height = width / aspect;
    min = ImVec2(std::floor(origin.x + (area.x - width) / 2), std::floor(origin.y + (area.y - height) / 2));
    max = ImVec2(min.x + width, min.y + height);
}

// The device as it looks, fitted into `area` at the cursor: its picture (skin.h), the screen (the
// running iOS, or the glass of a stopped device), and its buttons, which work like the real ones:
// held while the mouse button is. A stopped device is at its lock screen, and sliding its slider or
// pressing Sleep/Wake starts it.
void App::DeviceView(Device &device, Session *session, ImVec2 area) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    area = ImVec2(std::max(area.x, 40.0f), std::max(area.y, 40.0f));
    const Orientation orientation = session ? OrientationOf(device) : Orientation::Portrait;
    bool turned = false;
    const ImVec2 upright = session ? ScreenSize(*session, turned) : ImVec2(2, 3);
    Skin *skin = Skin::For(device.board);
    SkinLayout layout;
    if (skin) {
        layout = skin->Fit(origin, area, orientation);
    } else {   // no art: just the screen
        const float aspect = orientation == Orientation::Landscape ? upright.y / upright.x : upright.x / upright.y;
        FitRect(origin, area, aspect, layout.screenMin, layout.screenMax);
    }

    // The buttons first (they draw nothing themselves), so the picture can show them pressed.
    int hovered = -1;
    std::set<int> down = heldButtons_;
    const bool canPress = !session || session->state != "stopping";
    for (const SkinLayout::Button &button : layout.buttons) {
        if (!canPress || (!session && button.button != QEMU_IOS_BUTTON_POWER))
            continue;
        ImGui::PushID(button.button);
        ImGui::SetCursorScreenPos(button.hitMin);
        ImGui::InvisibleButton("button", ImVec2(button.hitMax.x - button.hitMin.x, button.hitMax.y - button.hitMin.y));
        if (ImGui::IsItemHovered()) {
            hovered = button.button;
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        if (ImGui::IsItemActive())
            down.insert(button.button);
        const char *name = button.button == QEMU_IOS_BUTTON_HOME     ? "Home"
                         : button.button == QEMU_IOS_BUTTON_POWER    ? "Sleep/Wake"
                         : button.button == QEMU_IOS_BUTTON_VOLUME_UP ? "Volume up"
                                                                       : "Volume down";
        const char *key = button.button == QEMU_IOS_BUTTON_HOME      ? "H"
                        : button.button == QEMU_IOS_BUTTON_POWER     ? "P"
                        : button.button == QEMU_IOS_BUTTON_VOLUME_UP ? "+"
                                                                       : "-";
        if (session) {
            if (ImGui::IsItemActivated())
                session->Send({{"cmd", "button"}, {"button", button.button}, {"down", true}});
            if (ImGui::IsItemDeactivated())
                session->Send({{"cmd", "button"}, {"button", button.button}, {"down", false}});
            std::string tip = std::string(name) + " (" + settings_.Shortcut(key) + ")";
            if (button.button == QEMU_IOS_BUTTON_POWER)
                tip += ". Hold it to power off.";
            Tooltip(tip.c_str());
        } else {
            if (ImGui::IsItemClicked())
                StartDevice(device);
            Tooltip("Sleep/Wake: starts the device");
        }
        ImGui::PopID();
    }

    ImDrawList *draw = ImGui::GetWindowDrawList();
    if (skin)
        skin->Draw(draw, layout, [&](int button) { return down.count(button) > 0; }, hovered);
    const ImVec2 screenSize(layout.screenMax.x - layout.screenMin.x, layout.screenMax.y - layout.screenMin.y);
    if (session) {
        DrawScreen(*session, layout.screenMin, screenSize, orientation);
    } else {
        ImVec2 knobMin, knobMax;
        float travel;
        LockSlider(layout.screenMin, layout.screenMax, knobMin, knobMax, travel);
        ImGui::SetCursorScreenPos(ImVec2(knobMin.x + slide_ * travel, knobMin.y));
        ImGui::InvisibleButton("slider", ImVec2(knobMax.x - knobMin.x, knobMax.y - knobMin.y));
        if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float mouse = ImGui::GetIO().MousePos.x;
        if (ImGui::IsItemActivated())
            slideFrom_ = mouse - slide_ * travel;
        if ((ImGui::IsItemActive() || ImGui::IsItemDeactivated()) && ImGui::IsMousePosValid())   // a quick flick moves and lets go at once
            slide_ = std::clamp((mouse - slideFrom_) / travel, 0.0f, 1.0f);
        if (!ImGui::IsItemActive() && slide_ > 0) {   // let go: it starts at the end, and slides back from anywhere else
            const bool start = slide_ > 0.97f;
            slide_ = start ? 0 : std::max(0.0f, slide_ - std::min(ImGui::GetIO().DeltaTime, 0.05f) * 5);
            animating_ = true;
            if (start)
                StartDevice(device);
        }
        DrawLockScreen(draw, layout.screenMin, layout.screenMax, device.Version(), "slide to start", slide_);
    }
    if (skin)
        skin->DrawGlare(draw, layout);

    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(area);
}

// Uploads the device's newest frame, and returns the screen's size upright, in pixels. A panel wider
// than tall (the iPad's) scans a quarter-turn from upright, so it's shown `turned`.
ImVec2 App::ScreenSize(Session &session, bool &turned) {
    Texture &texture = textures_[session.GetDevice().id];
    if (session.UpdateFrame())
        texture.Upload(session.FramePixels(), session.FrameWidth(), session.FrameHeight(), settings_.smooth);
    const float width = float(texture.width ? texture.width : session.screenWidth);
    const float height = float(texture.height ? texture.height : session.screenHeight);
    turned = width > height;
    return turned ? ImVec2(height, width) : ImVec2(width, height);
}

// Draws a frame of the panel into the rectangle at `min`, turned to `orientation`: each corner shows
// the pixel the turns put there.
void DrawPanel(ImDrawList *draw, const Texture &texture, ImVec2 min, ImVec2 size, Orientation orientation, bool turned) {
    const ImVec2 max(min.x + size.x, min.y + size.y);
    const ImVec2 corner[4] = {min, ImVec2(max.x, min.y), max, ImVec2(min.x, max.y)};
    const ImVec2 shown[4] = {ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1)};
    ImVec2 uv[4];
    for (int i = 0; i < 4; i++)
        uv[i] = ToPanel(shown[i], orientation, turned);
    draw->AddImageQuad(ImTextureID(intptr_t(texture.id)), corner[0], corner[1], corner[2], corner[3], uv[0], uv[1], uv[2],
                       uv[3]);
}

// Draws the screen into the rectangle at `screen` (as shown, turned to `orientation`) and makes it
// touchable.
void App::DrawScreen(Session &session, ImVec2 screen, ImVec2 screenSize, Orientation orientation) {
    bool turned;
    ScreenSize(session, turned);
    const Texture &texture = textures_[session.GetDevice().id];
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImVec2 screenEnd(screen.x + screenSize.x, screen.y + screenSize.y);
    if (texture.id && !session.sleeping) {
        DrawPanel(draw, texture, screen, screenSize, orientation, turned);
    } else {
        draw->AddRectFilled(screen, screenEnd, IM_COL32(0, 0, 0, 255));
        const char *text = session.state == "loading" ? "Loading..."
                           : !texture.id              ? "Starting iOS..."
                                                      : "Display off: click to wake";
        const ImVec2 size = ImGui::CalcTextSize(text);
        draw->AddText(ImVec2(screen.x + (screenSize.x - size.x) / 2, screen.y + (screenSize.y - size.y) / 2),
                      IM_COL32(200, 200, 200, 255), text);
    }
    ScreenTouch(session, screen, screenSize, orientation, turned);
}

float ControlRadius() { return ImGui::GetFontSize() * 1.1f; }

// A control's fingers in window pixels, for the screen at `origin`, `size` big.
std::vector<ImVec2> ControlSpots(const Control &control, ImVec2 origin, ImVec2 size) {
    std::vector<ImVec2> spots = control.spots;
    for (ImVec2 &spot : spots)
        spot = ImVec2(origin.x + spot.x * size.x, origin.y + spot.y * size.y);
    return spots;
}

// A key's name for people. ImGui names a controller's buttons by position and its own numbers, which
// don't say what's printed on an Xbox controller.
std::string KeyLabel(ImGuiKey key) {
    switch (key) {
    case ImGuiKey_None: return "?";
    case ImGuiKey_GamepadStart: return "Start";
    case ImGuiKey_GamepadBack: return "Back";
    case ImGuiKey_GamepadFaceDown: return "A";
    case ImGuiKey_GamepadFaceRight: return "B";
    case ImGuiKey_GamepadFaceLeft: return "X";
    case ImGuiKey_GamepadFaceUp: return "Y";
    case ImGuiKey_GamepadDpadUp: return "D-pad Up";
    case ImGuiKey_GamepadDpadLeft: return "D-pad Left";
    case ImGuiKey_GamepadDpadDown: return "D-pad Down";
    case ImGuiKey_GamepadDpadRight: return "D-pad Right";
    case ImGuiKey_GamepadL1: return "LB";
    case ImGuiKey_GamepadR1: return "RB";
    case ImGuiKey_GamepadL2: return "LT";
    case ImGuiKey_GamepadR2: return "RT";
    case ImGuiKey_GamepadLStickUp: return "Left stick Up";
    case ImGuiKey_GamepadLStickLeft: return "Left stick Left";
    case ImGuiKey_GamepadLStickDown: return "Left stick Down";
    case ImGuiKey_GamepadLStickRight: return "Left stick Right";
    case ImGuiKey_GamepadRStickUp: return "Right stick Up";
    case ImGuiKey_GamepadRStickLeft: return "Right stick Left";
    case ImGuiKey_GamepadRStickDown: return "Right stick Down";
    case ImGuiKey_GamepadRStickRight: return "Right stick Right";
    case ImGuiKey_GamepadL3: return "L3";
    case ImGuiKey_GamepadR3: return "R3";
    default: return ImGui::GetKeyName(key);
    }
}

bool g_testGamepad = false;   // IOS_EMULATOR_UI_GAMEPAD is playing the controller, with any window in front

// Whether the controller is meant for iOS. XInput answers whichever window is in front, so without
// this, a game in another window would be pressing on the device too.
bool GamepadInFront() {
    return g_testGamepad || GetForegroundWindow() == static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw);
}

// A control's label: its key's name, with the finger count on a multi-finger tap.
std::string ControlLabel(const Control &control) {
    std::string label = KeyLabel(control.key);
    if (control.type == ControlType::MultiTap)
        label += " x" + std::to_string(control.spots.size());
    return label;
}

// The centre of a control's label, in window pixels. A tap's is in its circle. A multi-finger tap's
// sits above its fingers, clear of them (below them at the top of the screen), because the editor
// drags them all by it. `top` is the screen's top edge.
ImVec2 LabelCentre(const Control &control, const std::vector<ImVec2> &spots, float top) {
    if (control.type == ControlType::Tap)
        return spots.front();
    ImVec2 low = spots.front(), high = spots.front();
    for (const ImVec2 &spot : spots) {
        low = ImVec2(std::min(low.x, spot.x), std::min(low.y, spot.y));
        high = ImVec2(std::max(high.x, spot.x), std::max(high.y, spot.y));
    }
    const float clear = ControlRadius() + ImGui::GetFontSize() / 2 + 4;
    const float above = low.y - clear;
    return ImVec2((low.x + high.x) / 2, above - ImGui::GetFontSize() / 2 >= top ? above : high.y + clear);
}

// A label centred on `centre`, over a dark patch that keeps it readable on any screen.
void DrawLabel(ImDrawList *draw, const std::string &label, ImVec2 centre, ImU32 shade, float opacity) {
    const ImVec2 text = ImGui::CalcTextSize(label.c_str());
    const ImVec2 at(centre.x - text.x / 2, centre.y - text.y / 2);
    draw->AddRectFilled(ImVec2(at.x - 3, at.y), ImVec2(at.x + text.x + 3, at.y + text.y), shade, 3);
    draw->AddText(at, ImGui::GetColorU32(ImVec4(1, 1, 1, opacity)), label.c_str());
}

// Draws a control over the screen. `opacity` makes it faint while playing and solid in the editor.
// A tap is a ring for each finger and its label. A joystick is a ring of its radius (`width` is the
// screen's, in pixels), a dot for its finger at `dot`, and each direction's key outside the ring on
// that side.
void DrawControl(ImDrawList *draw, const Control &control, const std::vector<ImVec2> &spots, float top, float width,
                 ImVec2 dot, ImVec4 ink, float opacity) {
    const ImU32 ring = ImGui::GetColorU32(ImVec4(ink.x, ink.y, ink.z, opacity));
    const ImU32 shade = IM_COL32(0, 0, 0, int(120 * opacity));
    if (control.type == ControlType::Joystick) {
        const ImVec2 centre = spots.front();
        const float radius = control.radius * width;
        draw->AddCircleFilled(centre, radius, shade);
        draw->AddCircle(centre, radius, ring, 0, 2);
        draw->AddCircleFilled(dot, ControlRadius() / 2, ring);
        const ImVec2 sides[kJoystickKeys] = {ImVec2(0, -1), ImVec2(-1, 0), ImVec2(0, 1), ImVec2(1, 0)};   // as kDirections
        for (int i = 0; i < kJoystickKeys; i++) {
            const std::string label = KeyLabel(control.directions[i]);
            const ImVec2 text = ImGui::CalcTextSize(label.c_str());
            const float clear = radius + (sides[i].x != 0 ? text.x : text.y) / 2 + 5;
            DrawLabel(draw, label, ImVec2(centre.x + sides[i].x * clear, centre.y + sides[i].y * clear), shade, opacity);
        }
        return;
    }
    for (const ImVec2 &spot : spots) {
        draw->AddCircleFilled(spot, ControlRadius(), shade);
        draw->AddCircle(spot, ControlRadius(), ring, 0, 2);
    }
    DrawLabel(draw, ControlLabel(control), LabelCentre(control, spots, top), shade, opacity);
}

// Everything that touches the screen, gathered into one list each frame. The mouse is a finger:
// press, drag and release on the screen. On boards with multi-touch, a key held as the drag starts
// sets its gesture until it ends: Alt adds a second, mirrored finger (pinch and rotate), and Shift
// turns the mouse into a row of fingers that move with it (multi-finger swipes). Alt wins if both
// are held. In Controls mode, the keys bound to controls are fingers too. The editor's circles come
// first, which gives them the mouse before the screen.
void App::ScreenTouch(Session &session, ImVec2 origin, ImVec2 size, Orientation orientation, bool turned) {
    const Device &device = session.GetDevice();
    Layout &layout = keymaps_[device.id].For(orientation);
    if (editing_) {
        ControlEditor(device, layout, origin, size);
    } else if (settings_.keyboard == KeyboardMode::Controls && settings_.showControls && !session.sleeping) {
        for (int index = 0; index < int(layout.controls.size()); index++) {
            const Control &control = layout.controls[index];
            const std::vector<ImVec2> spots = ControlSpots(control, origin, size);
            ImVec2 dot = spots.front();
            for (const HeldControl &held : heldControls_)
                if (held.control == index)
                    dot = ImVec2(origin.x + held.at.x * size.x, origin.y + held.at.y * size.y);
            DrawControl(ImGui::GetWindowDrawList(), control, spots, origin.y, size.x, dot, ImVec4(1, 1, 1, 1), 0.4f);
        }
    }

    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("screen", size);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float x = std::clamp((mouse.x - origin.x) / size.x, 0.0f, 1.0f);
    const float y = std::clamp((mouse.y - origin.y) / size.y, 0.0f, 1.0f);
    // While iOS has the display off, its touch panel is off too: a click wakes it with Home instead.
    if (ImGui::IsItemActivated() && session.sleeping) {
        session.Send({{"cmd", "button"}, {"button", QEMU_IOS_BUTTON_HOME}, {"down", true}});
        session.Send({{"cmd", "button"}, {"button", QEMU_IOS_BUTTON_HOME}, {"down", false}});
    } else if (ImGui::IsItemActivated() && !session.paused) {
        touching_ = true;
        const bool multiTouch = session.capabilities & QEMU_IOS_CAP_MULTITOUCH;
        twoFingers_ = ImGui::GetIO().KeyAlt && multiTouch;
        swipeRow_ = ImGui::GetIO().KeyShift && multiTouch && !twoFingers_;
    }
    if (!ImGui::IsItemActive() || session.paused)
        touching_ = false;

    std::vector<Finger> fingers;
    auto awayFromCursor = [&](int id, ImVec2 at) {   // a finger the cursor doesn't show, so it gets a circle
        fingers.push_back({id, at});
        ImGui::GetWindowDrawList()->AddCircle(ImVec2(origin.x + at.x * size.x, origin.y + at.y * size.y), 10,
                                              IM_COL32(255, 255, 255, 160), 0, 2);
    };
    if (touching_ && swipeRow_) {
        // The whole row shifts in from the edges, so it keeps its spacing. It's centred on the cursor,
        // which leaves every finger, the mouse's too, beside it.
        const float half = (kSwipeRow - 1) * kSwipeGap / 2;
        const float left = std::clamp(x, half, 1 - half) - half;
        awayFromCursor(kMouseFinger, ImVec2(left, y));
        for (int i = 1; i < kSwipeRow; i++)
            awayFromCursor(kSwipeFinger + i - 1, ImVec2(left + i * kSwipeGap, y));
    } else if (touching_) {
        fingers.push_back({kMouseFinger, ImVec2(x, y)});
        if (twoFingers_)
            awayFromCursor(kAltFinger, ImVec2(1 - x, 1 - y));
    }
    KeyFingers(session, layout, size.x / size.y, fingers);
    SendFingers(session, fingers, orientation, turned);
}

// Adds the fingers of the keys held down to `fingers`, oldest press first. A key counts from the
// moment it's pressed in Controls mode: one held through a rotation, say, must be pressed again. A
// controller's keys count as up while another window is in front. A joystick's finger lands at the
// centre and steers from the next frame on, by how far each of its held keys is pushed. `aspect` is
// the screen's width over its height.
void App::KeyFingers(Session &session, const Layout &layout, float aspect, std::vector<Finger> &fingers) {
    const ImGuiIO &io = ImGui::GetIO();
    const bool live = settings_.keyboard == KeyboardMode::Controls && !editing_ && !io.WantTextInput && !AnyPopupOpen() &&
                      session.state == "running" && !session.paused && !session.saving && !session.sleeping &&
                      !session.Stopping();
    if (!live) {
        heldControls_.clear();
        return;
    }
    const std::vector<Control> &controls = layout.controls;
    const bool inFront = GamepadInFront();
    auto heard = [&](ImGuiKey key) { return inFront || !ImGui::IsGamepadKey(key); };
    for (HeldControl &held : heldControls_) {
        const Control &control = controls[held.control];
        for (int k = 0; k < control.KeyCount(); k++)
            if ((held.keys >> k & 1) && !(heard(control.Key(k)) && ImGui::IsKeyDown(control.Key(k))))
                held.keys &= ~(1u << k);
    }
    heldControls_.erase(std::remove_if(heldControls_.begin(), heldControls_.end(),
                                       [](const HeldControl &held) { return held.keys == 0; }),
                        heldControls_.end());
    for (int index = 0; index < int(controls.size()); index++) {
        const Control &control = controls[index];
        for (int k = 0; k < control.KeyCount(); k++) {
            const ImGuiKey key = control.Key(k);
            const bool shortcut = io.KeyCtrl && key != ImGuiKey_LeftCtrl && key != ImGuiKey_RightCtrl && !ImGui::IsGamepadKey(key);
            if (key == ImGuiKey_None || !heard(key) || !ImGui::IsKeyPressed(key, false) || shortcut)
                continue;
            auto held = std::find_if(heldControls_.begin(), heldControls_.end(),
                                     [&](const HeldControl &h) { return h.control == index; });
            if (held == heldControls_.end())
                held = heldControls_.insert(held, {index, 0, control.spots.front()});
            held->keys |= 1u << k;
        }
    }
    for (HeldControl &held : heldControls_) {
        const Control &control = controls[held.control];
        if (held.landed && control.type == ControlType::Joystick) {
            std::array<float, kJoystickKeys> strengths{};   // only held keys: one down from before doesn't count
            for (int k = 0; k < kJoystickKeys; k++)
                if (held.keys >> k & 1)
                    strengths[k] = ImGui::GetKeyData(control.directions[k])->AnalogValue;
            held.at = JoystickStep(control, strengths, held.at, aspect);
        }
        held.landed = true;
    }

    if (session.capabilities & QEMU_IOS_CAP_MULTITOUCH) {
        for (const HeldControl &held : heldControls_) {
            const std::vector<ImVec2> &spots = controls[held.control].spots;
            fingers.push_back({KeyFinger(held.control, 0), held.at});
            for (int finger = 1; finger < int(spots.size()); finger++)
                fingers.push_back({KeyFinger(held.control, finger), spots[finger]});
        }
    } else if (fingers.empty() && !heldControls_.empty()) {   // one finger only: the first of the key pressed last
        const HeldControl &held = heldControls_.back();
        fingers.push_back({KeyFinger(held.control, 0), held.at});
    }
}

// Makes iOS's fingers match `fingers`: one touch command with what changed, or none. The engine
// takes a command whole or not at all, so what it would refuse mustn't get in (worker.h).
void App::SendFingers(Session &session, std::vector<Finger> fingers, Orientation orientation, bool turned) {
    // Fingers already down keep their place, and new ones get what's left of the panel's limit.
    std::stable_partition(fingers.begin(), fingers.end(), [&](const Finger &f) { return fingers_.count(f.id) > 0; });
    if (int(fingers.size()) > session.maxContacts)
        fingers.resize(session.maxContacts);

    Json contacts = Json::array();
    auto add = [&](int id, int phase, ImVec2 panel) {
        contacts.push_back(Json{{"id", id}, {"phase", phase}, {"x", panel.x}, {"y", panel.y}});
    };
    for (auto down = fingers_.begin(); down != fingers_.end();) {   // lifted first: it frees slots for new fingers
        const int id = down->first;
        if (std::any_of(fingers.begin(), fingers.end(), [&](const Finger &f) { return f.id == id; })) {
            ++down;
        } else {
            add(id, QEMU_IOS_TOUCH_END, down->second);
            down = fingers_.erase(down);
        }
    }
    for (const Finger &finger : fingers) {
        if (contacts.size() == QEMU_IOS_PORTABLE_MAX_CONTACTS)
            break;   // the rest follow next frame
        // The engine wants the panel's own coordinates, before the device's turn and the panel's.
        const ImVec2 panel = ToPanel(finger.at, orientation, turned);
        const auto down = fingers_.find(finger.id);
        if (down == fingers_.end())
            add(finger.id, QEMU_IOS_TOUCH_BEGIN, panel);
        else if (down->second.x != panel.x || down->second.y != panel.y)
            add(finger.id, QEMU_IOS_TOUCH_UPDATE, panel);
        fingers_[finger.id] = panel;
    }
    if (!contacts.empty())
        session.Send({{"cmd", "touch"}, {"contacts", contacts}});
}

// Runs at the start of each frame. What's held down makes sense only for one device, keyboard mode
// and orientation, and only while the window has the keyboard and the device runs. When any of that
// changes, everything lifts, so nothing stays stuck down.
void App::WatchHeldInput(Session *shown) {
    const std::string device = shown ? shown->GetDevice().id : "";
    const Orientation orientation = shown ? OrientationOf(shown->GetDevice()) : Orientation::Portrait;
    if (device != heldDevice_)
        editing_ = false;
    if (!editing_) {
        editorPopup_ = false;
        resizingControl_ = -1;
    }
    if (device != heldDevice_ || settings_.keyboard != heldMode_ || orientation != heldOrientation_ ||
        editing_ != heldEditing_ || ImGui::GetIO().AppFocusLost || (shown && shown->Stopping()))
        ReleaseHeldInput();
    heldDevice_ = device;
    heldMode_ = settings_.keyboard;
    heldOrientation_ = orientation;
    heldEditing_ = editing_;
}

// Lifts every finger and releases every hardware button held from the keyboard. Their keys may still
// be down, so a button is ignored until its key comes up (a Home that pressed itself again would be
// a double click).
void App::ReleaseHeldInput() {
    const auto found = sessions_.find(heldDevice_);
    if (found != sessions_.end()) {
        SendFingers(*found->second, {}, Orientation::Portrait, false);
        for (int button : heldButtons_)
            found->second->Send({{"cmd", "button"}, {"button", button}, {"down", false}});
    }
    fingers_.clear();
    heldControls_.clear();
    touching_ = false;
    ignoredButtons_.insert(heldButtons_.begin(), heldButtons_.end());
    heldButtons_.clear();
}

// ---- Fullscreen ------------------------------------------------------------------------------

// The icons of the fullscreen controls, drawn in `ink` inside a round button of radius r at c.

// Volume: a speaker with a plus or a minus beside it.
void DrawVolumeIcon(ImDrawList *draw, ImVec2 c, float r, ImU32 ink, bool up) {
    const float width = r * 0.11f;
    draw->AddRectFilled(ImVec2(c.x - r * 0.52f, c.y - r * 0.15f), ImVec2(c.x - r * 0.32f, c.y + r * 0.15f), ink);
    draw->AddQuadFilled(ImVec2(c.x - r * 0.32f, c.y - r * 0.15f), ImVec2(c.x - r * 0.06f, c.y - r * 0.40f),
                        ImVec2(c.x - r * 0.06f, c.y + r * 0.40f), ImVec2(c.x - r * 0.32f, c.y + r * 0.15f), ink);
    const ImVec2 sign(c.x + r * 0.32f, c.y);
    draw->AddLine(ImVec2(sign.x - r * 0.17f, sign.y), ImVec2(sign.x + r * 0.17f, sign.y), ink, width);
    if (up)
        draw->AddLine(ImVec2(sign.x, sign.y - r * 0.17f), ImVec2(sign.x, sign.y + r * 0.17f), ink, width);
}

// Home, as on the device: a ring with a rounded square inside.
void DrawHomeIcon(ImDrawList *draw, ImVec2 c, float r, ImU32 ink) {
    const float width = r * 0.08f, half = r * 0.24f;
    draw->AddCircle(c, r * 0.62f, ink, 0, width);
    draw->AddRect(ImVec2(c.x - half, c.y - half), ImVec2(c.x + half, c.y + half), ink, half * 0.4f, width);
}

// Sleep/Wake: the power symbol, a circle open at the top with a line through the gap.
void DrawPowerIcon(ImDrawList *draw, ImVec2 c, float r, ImU32 ink) {
    const float width = r * 0.11f, radius = r * 0.40f, pi = 3.14159265f, gap = 0.75f;
    draw->PathArcTo(c, radius, -pi / 2 + gap, 3 * pi / 2 - gap, 32);
    draw->PathStroke(ink, width);
    draw->AddLine(ImVec2(c.x, c.y - radius * 1.25f), ImVec2(c.x, c.y - radius * 0.2f), ink, width);
}

// Rotate: an arrow going three quarters of the way round.
void DrawRotateIcon(ImDrawList *draw, ImVec2 c, float r, ImU32 ink) {
    const float width = r * 0.10f, radius = r * 0.38f, pi = 3.14159265f;
    const float from = -pi * 0.35f, to = pi * 1.15f;
    draw->PathArcTo(c, radius, from, to, 32);
    draw->PathStroke(ink, width);
    // the arrowhead at the arc's end, pointing along it
    const ImVec2 tip(c.x + std::cos(to) * radius, c.y + std::sin(to) * radius);
    const ImVec2 along(-std::sin(to), std::cos(to)), out(std::cos(to), std::sin(to));
    const float head = r * 0.2f;
    draw->AddTriangleFilled(ImVec2(tip.x + along.x * head, tip.y + along.y * head),
                            ImVec2(tip.x + out.x * head * 0.8f, tip.y + out.y * head * 0.8f),
                            ImVec2(tip.x - out.x * head * 0.8f, tip.y - out.y * head * 0.8f), ink);
}

// Leave fullscreen: four corners pointing inward.
void DrawExitFullscreenIcon(ImDrawList *draw, ImVec2 c, float r, ImU32 ink) {
    const float width = r * 0.09f, outer = r * 0.42f, inner = r * 0.14f;
    for (float sx : {-1.0f, 1.0f})
        for (float sy : {-1.0f, 1.0f}) {
            const ImVec2 corner[] = {ImVec2(c.x + sx * outer, c.y + sy * inner), ImVec2(c.x + sx * inner, c.y + sy * inner),
                                     ImVec2(c.x + sx * inner, c.y + sy * outer)};
            draw->AddPolyline(corner, 3, ink, width);
        }
}

// Fullscreen: the screen as large as the monitor allows, on black, with the controls over it.
void App::FullscreenView(Session &session) {
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 1));
    ImGui::Begin("fullscreen", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    bool turned;
    const Orientation orientation = OrientationOf(session.GetDevice());
    ImVec2 shown = ScreenSize(session, turned);
    if (orientation == Orientation::Landscape)
        shown = ImVec2(shown.y, shown.x);
    const float scale = std::min(viewport->Size.x / shown.x, viewport->Size.y / shown.y);
    const ImVec2 size(shown.x * scale, shown.y * scale);
    DrawScreen(session,
               ImVec2(viewport->Pos.x + (viewport->Size.x - size.x) / 2, viewport->Pos.y + (viewport->Size.y - size.y) / 2),
               size, orientation);
    ImGui::End();
    if (settings_.fullscreenBar)
        FullscreenControls(session);   // a window of its own, so it sits over the screen
    HardwareKeys(session);
}

// The fullscreen controls along the bottom: Volume down and up, Home, Sleep/Wake, Rotate and Leave
// fullscreen. They show when the mouse moves and fade out a few seconds after it stops, unless
// it's over them.
void App::FullscreenControls(Session &session) {
    const ImGuiIO &io = ImGui::GetIO();
    const double now = ImGui::GetTime();
    if (io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || ImGui::IsAnyMouseDown())
        controlsShownAt_ = now;
    const float alpha = std::clamp(float(controlsShownAt_ + 2.5 - now) / 0.3f, 0.0f, 1.0f);   // fades in its last 0.3 s
    if (alpha <= 0)
        return;

    const float button = ImGui::GetFontSize() * 2.8f, gap = button * 0.3f, pad = button * 0.2f;
    const ImVec2 size(6 * button + 6 * gap + 2 * pad, button + 2 * pad);   // 6 buttons, the last set apart
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    const ImVec2 at(viewport->Pos.x + (viewport->Size.x - size.x) / 2,
                    viewport->Pos.y + viewport->Size.y - size.y - button * 0.4f);
    ImGui::SetNextWindowPos(at);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, 0));
    ImGui::Begin("fullscreen controls", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImDrawList *draw = ImGui::GetWindowDrawList();
    auto gray = [&](int value, int opacity) { return IM_COL32(value, value, value, int(opacity * alpha)); };
    draw->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y), gray(18, 215), size.y / 2);

    // A round button with an icon; returns whether it was clicked.
    auto roundButton = [&](const char *id, const std::string &tip, const std::function<void(ImVec2, float, ImU32)> &icon) {
        const bool clicked = ImGui::InvisibleButton(id, ImVec2(button, button));
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 c(min.x + button / 2, min.y + button / 2);
        draw->AddCircleFilled(c, button / 2, gray(255, ImGui::IsItemActive() ? 90 : ImGui::IsItemHovered() ? 55 : 28));
        icon(c, button / 2, gray(240, 255));
        Tooltip(tip.c_str());
        return clicked;
    };
    // A device button: held down while the mouse button is, like the real one.
    auto deviceButton = [&](const char *id, int which, const std::string &tip, const std::function<void(ImVec2, float, ImU32)> &icon) {
        roundButton(id, tip, icon);
        if (ImGui::IsItemActivated())
            session.Send({{"cmd", "button"}, {"button", which}, {"down", true}});
        if (ImGui::IsItemDeactivated())
            session.Send({{"cmd", "button"}, {"button", which}, {"down", false}});
        ImGui::SameLine();
    };
    deviceButton("voldown", QEMU_IOS_BUTTON_VOLUME_DOWN, "Volume down (" + settings_.Shortcut("-") + ")",
                 [&](ImVec2 c, float r, ImU32 ink) { DrawVolumeIcon(draw, c, r, ink, false); });
    deviceButton("volup", QEMU_IOS_BUTTON_VOLUME_UP, "Volume up (" + settings_.Shortcut("+") + ")",
                 [&](ImVec2 c, float r, ImU32 ink) { DrawVolumeIcon(draw, c, r, ink, true); });
    deviceButton("home", QEMU_IOS_BUTTON_HOME, "Home (" + settings_.Shortcut("H") + ")",
                 [&](ImVec2 c, float r, ImU32 ink) { DrawHomeIcon(draw, c, r, ink); });
    deviceButton("power", QEMU_IOS_BUTTON_POWER, "Sleep/Wake (" + settings_.Shortcut("P") + "). Hold it to power off.",
                 [&](ImVec2 c, float r, ImU32 ink) { DrawPowerIcon(draw, c, r, ink); });
    if (roundButton("rotate", "Rotate (" + settings_.Shortcut("R") + ")",
                    [&](ImVec2 c, float r, ImU32 ink) { DrawRotateIcon(draw, c, r, ink); }))
        Rotate(session.GetDevice());
    ImGui::SameLine();
    // A thin line, then Leave fullscreen.
    const float lineX = ImGui::GetCursorScreenPos().x;   // halfway between Sleep/Wake and Leave
    draw->AddLine(ImVec2(lineX, at.y + pad + button * 0.2f), ImVec2(lineX, at.y + pad + button * 0.8f), gray(255, 60),
                  1.5f);
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x + gap, ImGui::GetCursorScreenPos().y));
    if (roundButton("leave", "Leave fullscreen (F11 or Esc)",
                    [&](ImVec2 c, float r, ImU32 ink) { DrawExitFullscreenIcon(draw, c, r, ink); }))
        fullscreen_ = false;
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
        controlsShownAt_ = now;   // stays while the mouse rests on it
    ImGui::End();
    ImGui::PopStyleVar(3);
}

// ---- Keyboard --------------------------------------------------------------------------------

// The hardware shortcuts: H Home, P Sleep/Wake, + and - volume (held while the key is), R rotates,
// arrows tilt. In Typing and Controls modes the keys do something else, so these take Ctrl. In
// Controls mode a controller has them too, without Ctrl: Back Home, Start Sleep/Wake, LB and RB volume
// down and up, each only while no control has that button.
void App::HardwareKeys(Session &session) {
    const ImGuiIO &io = ImGui::GetIO();
    const bool typing = io.WantTextInput || editorPopup_ || AnyPopupOpen() || session.Stopping() || session.saving;
    const bool modifiers = io.KeyCtrl == settings_.ShortcutsTakeCtrl() && !io.KeyAlt && !io.KeyShift;
    auto key = [&](ImGuiKey k) { return !typing && modifiers && ImGui::IsKeyDown(k); };
    const Device &device = session.GetDevice();
    const std::vector<Control> &controls = keymaps_[device.id].For(OrientationOf(device)).controls;
    auto pad = [&](ImGuiKey k) {
        return !typing && settings_.keyboard == KeyboardMode::Controls && ImGui::IsKeyDown(k) &&
               KeyOwner(controls, -1, 0, k).empty();
    };
    const std::pair<bool, int> buttons[] = {
        {key(ImGuiKey_H) || pad(ImGuiKey_GamepadBack), QEMU_IOS_BUTTON_HOME},
        {key(ImGuiKey_P) || pad(ImGuiKey_GamepadStart), QEMU_IOS_BUTTON_POWER},
        {key(ImGuiKey_Equal) || key(ImGuiKey_KeypadAdd) || pad(ImGuiKey_GamepadR1), QEMU_IOS_BUTTON_VOLUME_UP},
        {key(ImGuiKey_Minus) || key(ImGuiKey_KeypadSubtract) || pad(ImGuiKey_GamepadL1), QEMU_IOS_BUTTON_VOLUME_DOWN},
    };
    const bool inFront = GamepadInFront();
    for (const auto &[down, button] : buttons) {
        if (!down)
            ignoredButtons_.erase(button);
        else if (!inFront)                    // only the controller gets here: it stays ignored until it comes up,
            ignoredButtons_.insert(button);   // so coming back to this window with it held doesn't press it
        if (down == bool(heldButtons_.count(button)) || ignoredButtons_.count(button))
            continue;
        if (down)
            heldButtons_.insert(button);
        else
            heldButtons_.erase(button);
        session.Send({{"cmd", "button"}, {"button", button}, {"down", down}});
    }
    if (!typing && modifiers && ImGui::IsKeyPressed(ImGuiKey_R, false))
        Rotate(session.GetDevice());
    const bool tilt = settings_.tilt;
    double a[3];
    if (motion_.Step(OrientationOf(session.GetDevice()), tilt && key(ImGuiKey_LeftArrow), tilt && key(ImGuiKey_RightArrow),
                     tilt && key(ImGuiKey_UpArrow), tilt && key(ImGuiKey_DownArrow), a))
        session.Send({{"cmd", "motion"}, {"x", a[0]}, {"y", a[1]}, {"z", a[2]}});
    SendKeys(session);
}

// Turns the device between portrait and landscape: the picture turns, and the accelerometer tells
// iOS (Motion), which turns the apps that support it.
void App::Rotate(const Device &device) {
    orientations_[device.id] =
        OrientationOf(device) == Orientation::Portrait ? Orientation::Landscape : Orientation::Portrait;
}

// In Typing mode, what you type goes to iOS while no text box here has focus: the characters as
// typed (Shift and AltGr included), Backspace and Enter. The worker types them into the text field
// that has focus in iOS (worker.h, "type").
void App::SendKeys(Session &session) {
    const ImGuiIO &io = ImGui::GetIO();
    if (settings_.keyboard != KeyboardMode::Typing || io.WantTextInput || editorPopup_ || AnyPopupOpen() || session.saving)
        return;
    std::wstring text;
    for (ImWchar c : io.InputQueueCharacters)
        if (c >= 0x20 && c != 0x7f)   // not control characters (Ctrl+H and the like come as these)
            text += wchar_t(c);
    if (!io.KeyCtrl && !io.KeyAlt) {   // Ctrl+arrows tilt; Alt is for the second finger
        if (ImGui::IsKeyPressed(ImGuiKey_Backspace))   // repeats while held, as typing does
            text += L'\b';
        if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))
            text += L'\n';
    }
    if (!text.empty()) {
        session.typingProblem.clear();
        session.Send({{"cmd", "type"}, {"text", Narrow(text)}});
    }
}

void App::TogglePause(Session &session) {
    session.paused = !session.paused;   // at once: no finger may start once the engine has stopped
    session.Send({{"cmd", "pause"}, {"paused", session.paused}});
}

// The black bar along the bottom: Rotate, Pause, Screenshot, Record, Fullscreen, Save, Load, Sound,
// Internet and Proxy. The hardware buttons are on the device itself, and Shut Down is in the toolbar.
void App::DeviceBar(Session &session) {
    const bool ready = (session.state == "running" || session.state == "paused") && !session.saving;
    const bool accelerometer = session.capabilities & QEMU_IOS_CAP_ACCEL;
    const bool landscape = OrientationOf(session.GetDevice()) == Orientation::Landscape;
    BeginBottomBar(10);
    if (BottomItem(icon::kRotate, "Rotate",
                   std::string(landscape ? "Back to portrait" : "Turn to landscape") + " (" + settings_.Shortcut("R") + ")" +
                       (accelerometer ? "" : ". This device has no accelerometer, so iOS itself doesn't turn."),
                   landscape))
        Rotate(session.GetDevice());
    ImGui::BeginDisabled(!ready);
    if (BottomItem(session.paused ? icon::kPlay : icon::kPause, session.paused ? "Resume" : "Pause", "", session.paused))
        TogglePause(session);
    if (BottomItem(icon::kCamera, "Screenshot", "Save a screenshot to Pictures\\iOS-Emulator"))
        SaveScreenshot(session);
    const ImVec4 red(1.0f, 0.32f, 0.28f, 1), orange(1.0f, 0.68f, 0.2f, 1);
    if (BottomItem(icon::kRecord, "Record", session.recording ? "Stop recording and save the video" : "Record the screen and sound to a video in Videos\\iOS-Emulator",
                   session.recording, session.recording ? &red : nullptr))
        ToggleRecording(session);
    ImGui::EndDisabled();
    if (BottomItem(icon::kFullscreen, "Fullscreen", "Only the screen, on the whole monitor (F11). F11 or Esc leaves it."))
        EnterFullscreen();

    ImGui::BeginDisabled(!ready);
    openSavePopup_ |= BottomItem(icon::kSave, "Save",
                                 "Save the device as it is now, to carry on from there later. " + settings_.Shortcut("F5") + " saves over the quick save.");
    ImGui::EndDisabled();
    if (BottomItem(icon::kLoad, "Load", "Carry on from a saved state. " + settings_.Shortcut("F9") + " loads the quick save."))
        OpenSlots(session.GetDevice());

    if (BottomItem(session.muted ? icon::kMute : icon::kVolume, "Sound", session.muted ? "Sound is off" : "Sound is on", !session.muted)) {
        session.muted = !session.muted;
        session.Send({{"cmd", "mute"}, {"muted", session.muted}});
    }
    ImGui::BeginDisabled(!ready);
    if (BottomItem(icon::kGlobe, "Internet",
                   std::string("Internet is ") + (session.internet ? "on" : "off") + ": lets iOS reach the internet through your connection (Cydia needs it).",
                   session.internet)) {
        session.internet = !session.internet;
        session.Send({{"cmd", "internet"}, {"on", session.internet}});
    }
    const std::string proxyTip = std::string("Web proxy is ") + (session.webProxy ? "on" : "off") + ". " + kWebProxyTip +
                                 (session.proxyStatus.empty() ? "" : "\n\n" + session.proxyStatus);
    if (BottomItem(icon::kLock, "Proxy", proxyTip, session.webProxy, session.proxyError ? &orange : nullptr)) {
        session.webProxy = !session.webProxy;
        session.Send({{"cmd", "webproxy"}, {"on", session.webProxy}});
    }
    ImGui::EndDisabled();
    EndBottomBar();
    if (openSavePopup_)
        ImGui::OpenPopup("Save state");
    openSavePopup_ = false;
    SaveStatePopup(session);
}

// The row under the device: the keyboard's mode, Edit controls, and the box for typing into iOS (or,
// in the editor, the buttons that add controls).
void App::KeyboardRow(Session &session) {
    const bool ready = (session.state == "running" || session.state == "paused") && !session.saving;
    const char *problemMark = "(!)";
    const float rowWidth = std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 34);
    CenterRow(rowWidth);
    const float rowStart = ImGui::GetCursorScreenPos().x;
    KeyboardBadge();
    ImGui::SameLine();
    if (editing_) {
        const Device &device = session.GetDevice();
        if (Button("Add Tap"))
            AddControl(device, ControlType::Tap);
        Tooltip("A key that holds one finger on the screen.");
        ImGui::SameLine();
        if (Button("Add Multi-finger tap"))
            AddControl(device, ControlType::MultiTap);
        Tooltip("A key that holds several fingers on the screen. Drag each one where you want it.");
        ImGui::SameLine();
        if (Button("Add Joystick"))
            AddControl(device, ControlType::Joystick);
        Tooltip("Four keys that steer one finger around a ring. It starts on W, A, S and D, taking them from any "
                "other control here. Right-click it for a controller's D-pad or left stick.");
        return;
    }

    // Typing: the worker types the text into the text field that has focus in iOS (worker.h,
    // "type"). A (!) after the box tells what couldn't be typed.
    ImGui::BeginDisabled(!ready);
    float reserve = ImGui::GetCursorScreenPos().x - rowStart + ButtonWidth("Type") + 8;
    if (!session.typingProblem.empty())
        reserve += ImGui::CalcTextSize(problemMark).x + 8;
    ImGui::SetNextItemWidth(rowWidth - reserve);
    bool enter = ImGui::InputTextWithHint("##type", "Type into iOS (Enter sends)", &typeText_,
                                          ImGuiInputTextFlags_EnterReturnsTrue);
    Tooltip("Typed into the text field that has focus in iOS, so tap one first.");
    ImGui::SameLine();
    if ((Button("Type") || enter) && !typeText_.empty()) {
        session.typingProblem.clear();
        session.Send({{"cmd", "type"}, {"text", typeText_}});
        typeText_.clear();
    }
    ImGui::EndDisabled();
    if (!session.typingProblem.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(kWarn, "%s", problemMark);
        Tooltip(session.typingProblem);
    }
}

// The keyboard's mode, and Edit controls. The badge turns Controls mode on and off, as F2 does.
void App::KeyboardBadge() {
    const bool controls = settings_.keyboard == KeyboardMode::Controls;
    const bool clicked = Button(kKeyboardModes[int(settings_.keyboard)], ImVec2(0, 0), controls ? Look::Blue : Look::Plain);
    Tooltip(controls ? std::string("Keys hold fingers on the screen, and shortcuts take Ctrl. Click or press F2 to go back to ") +
                           kKeyboardModes[int(settings_.beforeControls)] + "."
                     : std::string("Click or press F2 for Controls, where keys hold fingers on the screen. Shortcuts and "
                                   "Typing are chosen in Settings."));
    if (clicked)
        ToggleControlsMode();
    ImGui::SameLine();
    if (IconButton(icon::kEdit, "Edit controls",
                   "Edit controls: keys that hold fingers on the screen. Drag a finger to place it, drag a "
                   "multi-finger tap's label to move all its fingers, drag a joystick's rim to resize it, and "
                   "right-click to change a control.",
                   editing_))
        editing_ = !editing_;
}

// Into Controls mode, or back to the mode it came from.
void App::ToggleControlsMode() {
    const bool on = settings_.keyboard == KeyboardMode::Controls;
    settings_.SetKeyboard(on ? settings_.beforeControls : KeyboardMode::Controls);
    settings_.Save();
}

// The editor, over the screen: drag a finger to place it, drag a multi-finger tap's label to move
// all its fingers, drag a joystick's centre to move it and its rim to resize it, and right-click any
// of them for the control's popup. The device gets no touches from the controls meanwhile; the mouse
// still works on the rest of the screen.
void App::ControlEditor(const Device &device, Layout &layout, ImVec2 origin, ImVec2 size) {
    const ImGuiIO &io = ImGui::GetIO();
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const float side = ControlRadius() * 2;
    constexpr int kRimGrip = -2;
    std::vector<Control> &controls = layout.controls;
    for (int index = 0; index < int(controls.size()); index++) {
        Control &control = controls[index];
        const std::vector<ImVec2> spots = ControlSpots(control, origin, size);
        const bool joystick = control.type == ControlType::Joystick;
        const float radius = control.radius * size.x;
        const float fromCentre = std::hypot(io.MousePos.x - spots.front().x, io.MousePos.y - spots.front().y);
        bool hot = false;
        // A part that can be grabbed, `extent` big around `centre`: one finger, -1 for all of them, or
        // a joystick's rim.
        auto grip = [&](int finger, ImVec2 centre, ImVec2 extent) {
            ImGui::PushID(finger);
            ImGui::SetCursorScreenPos(ImVec2(centre.x - extent.x / 2, centre.y - extent.y / 2));
            ImGui::InvisibleButton("grip", extent);
            hot |= ImGui::IsItemHovered() || ImGui::IsItemActive();
            if (ImGui::IsItemActivated() && finger == kRimGrip)
                resizingControl_ = index;
            if (ImGui::IsItemActive() && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
                if (finger == kRimGrip)
                    control.radius = std::clamp(fromCentre / size.x, kMinJoystickRadius, kMaxJoystickRadius);
                else
                    MoveControl(control, ImVec2(io.MouseDelta.x / size.x, io.MouseDelta.y / size.y), finger);
            }
            if (ImGui::IsItemDeactivated()) {
                resizingControl_ = -1;
                SaveKeymap(device);
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                chosenControl_ = index;
                askingKey_ = false;
                openPopup_ = true;
            }
            ImGui::PopID();
        };
        ImGui::PushID(index);
        // A joystick's centre stays smaller than the ring, which leaves the rim free to grab.
        const float fingerSide = joystick ? std::min(side, radius) : side;
        for (int finger = 0; finger < int(spots.size()); finger++)
            grip(finger, spots[finger], ImVec2(fingerSide, fingerSide));
        if (control.type == ControlType::MultiTap) {
            const ImVec2 text = ImGui::CalcTextSize(ControlLabel(control).c_str());
            grip(-1, LabelCentre(control, spots, origin.y), ImVec2(text.x + 12, text.y + 4));
        }
        // The rim's grip follows the mouse along the ring: a square around all of it would also take
        // the clicks meant for the screen, in its corners and inside the ring.
        const float reach = ControlRadius() / 2;
        if (joystick && (resizingControl_ == index || std::abs(fromCentre - radius) <= reach))
            grip(kRimGrip, io.MousePos, ImVec2(reach * 2, reach * 2));
        ImGui::PopID();
        DrawControl(draw, control, spots, origin.y, size.x, spots.front(), hot ? ImVec4(0.40f, 0.72f, 1, 1) : ImVec4(1, 1, 1, 1), 1);
    }

    if (openPopup_)
        ImGui::OpenPopup("control");
    openPopup_ = false;
    if (ImGui::BeginPopup("control")) {
        ControlPopup(device, controls);
        ImGui::EndPopup();
    }
    editorPopup_ = ImGui::IsPopupOpen("control");
    if (!editorPopup_) {
        if (newControl_ && chosenControl_ >= 0 && chosenControl_ < int(controls.size()))
            controls.erase(controls.begin() + chosenControl_);   // no key was given
        chosenControl_ = -1;
        askingKey_ = newControl_ = false;
        keyRefusal_.clear();
    }
}

// The popup of the chosen control: its keys, its fingers and Delete. A key that another control holds
// is turned down, and it keeps waiting for one that's free.
void App::ControlPopup(const Device &device, std::vector<Control> &controls) {
    if (chosenControl_ < 0 || chosenControl_ >= int(controls.size())) {
        ImGui::CloseCurrentPopup();
        return;
    }
    Control &control = controls[chosenControl_];

    const bool joystick = control.type == ControlType::Joystick;
    if (askingKey_) {
        ImGui::Text("Press a key or controller button%s%s...", joystick ? " for " : "", joystick ? kDirections[keySlot_] : "");
        if (!keyRefusal_.empty())
            ImGui::TextColored(kWarn, "%s", keyRefusal_.c_str());
        DimText("Esc cancels");
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            keyRefusal_.clear();
            if (newControl_)
                ImGui::CloseCurrentPopup();   // ControlEditor removes it
            else
                askingKey_ = false;
            return;
        }
        for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; key++) {
            if (!BindableKey(ImGuiKey(key)) || !ImGui::IsKeyPressed(ImGuiKey(key), false) ||
                (ImGui::IsGamepadKey(ImGuiKey(key)) && !GamepadInFront()))
                continue;
            const std::string owner = KeyOwner(controls, chosenControl_, keySlot_, ImGuiKey(key));
            if (owner.empty()) {
                control.Key(keySlot_) = ImGuiKey(key);
                askingKey_ = newControl_ = false;
                keyRefusal_.clear();
                SaveKeymap(device);
            } else {
                keyRefusal_ = KeyLabel(ImGuiKey(key)) + " is taken by " + owner + ".";
            }
            break;
        }
        return;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        ImGui::CloseCurrentPopup();
    // A row for each key: the one of a tap, or a joystick's four.
    for (int slot = 0; slot < control.KeyCount(); slot++) {
        const ImGuiKey key = control.Key(slot);
        ImGui::PushID(slot);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s: %s", joystick ? kDirections[slot] : "Key", key == ImGuiKey_None ? "none" : KeyLabel(key).c_str());
        ImGui::SameLine(joystick ? ImGui::GetFontSize() * 10 : 0);   // room for "Left: Left stick Left"
        if (Button("Change key")) {
            askingKey_ = true;
            keySlot_ = slot;
        }
        ImGui::PopID();
    }
    if (joystick) {
        // All four keys at once. Like Add Joystick, it takes them from any other control here.
        auto preset = [&](const char *name, const std::array<ImGuiKey, kJoystickKeys> &keys) {
            if (!Button(name))
                return;
            for (ImGuiKey key : keys)
                ClearKey(controls, key);
            control.directions = keys;
            SaveKeymap(device);
        };
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Use:");
        ImGui::SameLine();
        preset("D-pad", kDpadKeys);
        ImGui::SameLine();
        preset("Left stick", kLeftStickKeys);
    }
    if (control.type == ControlType::MultiTap) {
        int fingers = int(control.spots.size());
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
        if (ImGui::SliderInt("Fingers", &fingers, kMinFingers, kMaxFingers))
            SetFingerCount(control, fingers);
        if (ImGui::IsItemDeactivatedAfterEdit())
            SaveKeymap(device);
    }
    if (Button("Delete")) {
        controls.erase(controls.begin() + chosenControl_);
        chosenControl_ = -1;
        SaveKeymap(device);
        ImGui::CloseCurrentPopup();
    }
}

// Places a new control at the centre of the screen and asks for its key. It's saved once it has one.
// A joystick needs no asking: it starts on its default keys, which other controls here give up.
void App::AddControl(const Device &device, ControlType type) {
    std::vector<Control> &controls = keymaps_[device.id].For(OrientationOf(device)).controls;
    Control control;
    control.type = type;
    if (type == ControlType::Joystick) {
        for (ImGuiKey key : control.directions)
            ClearKey(controls, key);
        controls.push_back(control);
        SaveKeymap(device);
        return;
    }
    if (type == ControlType::MultiTap) {
        SetFingerCount(control, kMinFingers);
        MoveControl(control, ImVec2(-0.06f, 0), -1);   // centred on the screen
    }
    controls.push_back(control);
    chosenControl_ = int(controls.size()) - 1;
    keySlot_ = 0;
    askingKey_ = newControl_ = true;
    openPopup_ = true;
}

void App::SaveKeymap(const Device &device) {
    try {
        keymaps_[device.id].Save(device.KeymapFile());
    } catch (const std::exception &e) {
        error_ = std::string("Couldn't save the controls: ") + e.what();
    }
}

void App::SaveScreenshot(Session &session) {
    if (session.FrameWidth() == 0)
        return;
    const fs::path path = UserFolder(FOLDERID_Pictures, "screenshots") / StampedName(session.GetDevice(), "png");
    try {
        WritePng(path, session.FramePixels().data(), session.FrameWidth(), session.FrameHeight());
        notice_ = "Saved " + PathText(path);
    } catch (const std::exception &e) {
        error_ = e.what();
    }
}

// Starts or ends the device's recording. The worker does the recording (recorder.h), so it goes on
// when another device is on screen. The video keeps the orientation the device has now.
void App::ToggleRecording(Session &session) {
    if (session.recording) {
        session.Send({{"cmd", "record"}});
        return;
    }
    const Device &device = session.GetDevice();
    try {
        const fs::path path = UserFolder(FOLDERID_Videos, "recordings") / StampedName(device, "mp4");
        session.Send({{"cmd", "record"},
                      {"to", PathText(path)},
                      {"landscape", OrientationOf(device) == Orientation::Landscape}});
    } catch (const std::exception &e) {
        error_ = e.what();
    }
}

void App::SettingsPage() {
    NavBar("Settings");
    BeginPage("settings", ImGui::GetFontSize() * 44);
    bool changed = false;

    Heading("When a device starts");
    BeginList("sessions");
    changed |= SwitchRow("Internet", settings_.internet, "Devices start with internet access (you can switch it while one runs).");
    changed |= SwitchRow("Web proxy", settings_.webProxy, kWebProxyTip);
    changed |= SwitchRow("Headphones plugged in", settings_.headphones, "iOS plays through the headphone jack: stereo, without the speaker's EQ (a little faster).");
    changed |= SwitchRow("Muted", settings_.muted);
    EndList();

    Heading("Keyboard");
    const char *const modeNotes[] = {
        "The keys are the hardware shortcuts: H is Home, P is Sleep/Wake, and so on (see Help).",
        "What you type while a device is on screen goes into the text field that has focus in iOS. The shortcuts "
        "then take Ctrl (Ctrl+H for Home, and so on).",
        "Keys hold fingers on the screen, wherever you placed them with Edit controls under the device. The "
        "shortcuts then take Ctrl. F2 turns this mode on and off.",
    };
    int mode = int(settings_.keyboard);
    if (Segmented("mode", {std::begin(kKeyboardModes), std::end(kKeyboardModes)}, mode)) {
        settings_.SetKeyboard(KeyboardMode(mode));
        changed = true;
    }
    Footer(modeNotes[mode]);
    BeginList("keyboard");
    changed |= SwitchRow("Arrow keys tilt the device", settings_.tilt);
    changed |= SwitchRow("Show controls on the screen", settings_.showControls, "In Controls mode, faint labels on the screen show which key is where.");
    EndList();

    Heading("Display");
    BeginList("display");
    changed |= SwitchRow("Smooth scaling", settings_.smooth, "Off, the screen's pixels stay sharp.");
    changed |= SwitchRow("Show buttons in fullscreen", settings_.fullscreenBar,
                         "Moving the mouse brings up a bar with Home, volume and more. Off, use the keyboard: F11 or Esc leaves fullscreen.");
    EndList();
    if (changed)
        settings_.Save();

    Heading("Data folder");
    const bool busy = !sessions_.empty() || preparation_;
    std::error_code error;
    const fs::space_info space = fs::space(DataDir(), error);
    BeginList("data");
    InfoRow("Location", PathText(DataDir()));
    if (!error)
        InfoRow("Free on this drive", FormatBytes(space.available));
    ImGui::BeginDisabled(busy);
    if (LinkRow("Change...", "", busy ? "Shut every device down first." : "Keep the devices and downloads in another folder, such as one on a bigger drive."))
        PickDataFolder();
    if (DataDir() != HomeDir() && LinkRow("Use the default folder", "", PathText(HomeDir())))
        AskDataFolder(HomeDir());
    ImGui::EndDisabled();
    if (LinkRow("Open"))
        OpenFolder(DataDir());
    EndList();
    Footer(busy ? "Your devices, downloaded firmware and logs are here. It can be changed while no device is running or being prepared."
                : "Your devices, downloaded firmware and logs are here.");
    EndPage();
}

// ---- The data folder -------------------------------------------------------------------------

// Asks for a folder with the standard dialog. Returns an empty path if cancelled.
fs::path ChooseFolder(const fs::path &current) {
    fs::path chosen;
    IFileOpenDialog *dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return chosen;
    dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    dialog->SetTitle(L"Choose the data folder");
    IShellItem *item = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(current.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
        dialog->SetFolder(item);
        item->Release();
        item = nullptr;
    }
    if (SUCCEEDED(dialog->Show(static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw))) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            chosen = path;
        CoTaskMemFree(path);
        item->Release();
    }
    dialog->Release();
    return chosen;
}

void App::PickDataFolder() {
    const fs::path picked = ChooseFolder(DataDir());
    if (!picked.empty())
        AskDataFolder(DataFolderFor(picked));
}

// Goes over to `folder`, or asks first (DataFolderAlerts) if there are devices or downloads in it or
// in the one used now.
void App::AskDataFolder(const fs::path &folder) {
    std::error_code error;
    if (fs::equivalent(folder, DataDir(), error)) {
        ShowToast("That's the data folder already");
        return;
    }
    const std::string problem = DataFolderProblem(folder);
    if (!problem.empty())
        error_ = problem;
    else if (HoldsData(folder) || HoldsData(DataDir()))
        newDataFolder_ = folder;
    else
        UseDataFolder(folder);
}

void App::UseDataFolder(const fs::path &folder) {
    SetDataDir(folder);
    settings_.dataFolder = folder == HomeDir() ? "" : PathText(folder);
    OpenAppLog();
    Reload();
    if (!Selected())
        settings_.selected = devices_.empty() ? "" : devices_[0].id;
    try {
        settings_.Save();
        notice_ = "The data folder is now " + PathText(folder) + ".";
    } catch (const std::exception &e) {
        error_ = "The data folder is now " + PathText(folder) + ", but the choice couldn't be saved: " + e.what();
    }
}

// Whether to move the data to the new folder, then how the move is going.
void App::DataFolderAlerts() {
    if (dataMove_) {
        const DataMove::Status status = dataMove_->GetStatus();
        animating_ = true;
        if (!ImGui::IsPopupOpen("Moving Your Data"))
            ImGui::OpenPopup("Moving Your Data");
        if (BeginAlert("Moving Your Data")) {
            AlertText(status.step);
            ImGui::ProgressBar(float(status.fraction), ImVec2(-1, 0), "");
            ImGui::Spacing();
            if (AlertButtons({{"Cancel", Look::Glass}}) == 0)
                dataMove_->Cancel();
            if (status.finished)
                ImGui::CloseCurrentPopup();
            EndAlert();
        }
        if (status.finished) {
            const fs::path to = dataMove_->To();
            dataMove_.reset();
            if (status.error.empty())
                UseDataFolder(to);
            else
                error_ = "The data folder wasn't changed. " + status.error;
        }
        return;
    }

    const bool taken = HoldsData(newDataFolder_);   // the new folder has devices of its own
    const char *title = taken ? "Use This Folder's Devices?" : "Move Your Devices?";
    if (!ImGui::IsPopupOpen(title))
        ImGui::OpenPopup(title);
    if (!BeginAlert(title))
        return;
    if (taken)
        AlertText(PathText(newDataFolder_) + "\nalready holds devices or downloads. The app will show those instead, and what you have now stays in its folder.");
    else
        AlertText("Your devices and downloads can move to\n" + PathText(newDataFolder_) + "\nor stay where they are, while you start there with an empty library.");
    const int clicked = taken ? AlertButtons({{"Cancel", Look::Glass}, {"Use It", Look::Primary}})
                              : AlertButtons({{"Cancel", Look::Glass}, {"Start Empty", Look::Glass}, {"Move", Look::Primary}});
    if (clicked >= 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        const fs::path folder = std::move(newDataFolder_);
        newDataFolder_.clear();
        ImGui::CloseCurrentPopup();
        if (clicked == 2)
            dataMove_ = std::make_unique<DataMove>(DataDir(), folder);
        else if (clicked == 1)
            UseDataFolder(folder);
    }
    EndAlert();
}

// ---- Help ------------------------------------------------------------------------------------

void App::HelpPage() {
    NavBar("Help");
    BeginPage("help", ImGui::GetFontSize() * 44);
    Heading("Touch");
    BeginList("touch");
    InfoRow("Tap, swipe", "Click, drag");
    InfoRow("Pinch, rotate with two fingers", "Alt + drag");
    InfoRow("Swipe with four fingers", "Shift + drag");
    InfoRow("Home, Sleep/Wake, volume", "Click the device's own buttons, or hold them");
    EndList();
    Heading("Keys");
    BeginList("keys");
    InfoRow("Home", settings_.Shortcut("H"));
    InfoRow("Sleep/Wake (hold it to power off)", settings_.Shortcut("P"));
    InfoRow("Volume", settings_.Shortcut("+") + ", " + settings_.Shortcut("-"));
    InfoRow("Rotate", settings_.Shortcut("R"));
    InfoRow("Tilt", settings_.Shortcut("arrow keys"));
    InfoRow("Quick save, quick load", settings_.Shortcut("F5") + ", " + settings_.Shortcut("F9"));
    InfoRow("Controls mode on and off", "F2");
    InfoRow("Fullscreen", "F11 (F11 or Esc leaves it)");
    EndList();
    Footer(settings_.keyboard == KeyboardMode::Shortcuts ? "Type text into iOS with the box under the device, or choose Typing in Settings to type into it directly."
           : settings_.keyboard == KeyboardMode::Typing  ? "The keyboard is in Typing mode: what you type goes to iOS while a device is on screen, so the shortcuts take Ctrl."
                                                         : "The keyboard is in Controls mode: keys hold fingers on the screen, so the shortcuts take Ctrl.");
    Heading("Installing apps");
    BeginCard("apps");
    ImGui::TextWrapped("Drop an .ipa on the window while a device runs, or a .deb if it's jailbroken. The developer tools, behind the tab at the "
                       "device's right edge, have the rest: files, a terminal, logs and SSH.");
    EndList();
    Heading("About");
    BeginCard("about");
    ImGui::TextWrapped("iOS Emulator is free software under the GNU GPL, version 2 or later. It's built on LightTouch by Blake Lucas and qemu-ios. "
                       "It isn't affiliated with Apple.");
    EndList();
    EndPage();
}

// ---- Files and folders -----------------------------------------------------------------------

// Asks for a file with the standard Open dialog. Returns an empty path if cancelled.
fs::path ChooseFile(const wchar_t *filter) {
    wchar_t path[MAX_PATH * 2] = L"";
    OPENFILENAMEW dialog{sizeof dialog};
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = path;
    dialog.nMaxFile = DWORD(std::size(path));
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? fs::path(path) : fs::path();
}

// Devices LightTouch prepared on this computer that aren't in our library yet.
std::vector<fs::path> LightTouchDevices(const std::vector<Device> &ours) {
    std::vector<fs::path> found;
    wchar_t local[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH))
        return found;
    const fs::path records = fs::path(local) / "LightTouch" / "App" / "library" / "records";
    std::error_code error;
    for (const auto &entry : fs::directory_iterator(records, error)) {
        const std::string id = PathText(entry.path().filename());
        const bool imported = std::any_of(ours.begin(), ours.end(), [&](const Device &d) { return d.id == id; });
        if (!imported && fs::exists(entry.path() / "record.json"))
            found.push_back(entry.path());
    }
    return found;
}

// ---- Add Device ------------------------------------------------------------------------------

// A kind of device, as Add Device groups them: the product types that start with `prefix`.
struct Family {
    const char *prefix, *name;
};
const Family kFamilies[] = {{"iPhone", "iPhone"}, {"iPod", "iPod touch"}, {"iPad", "iPad"}};

// One of the devices in the catalog, with the range of versions it runs.
struct Product {
    std::string type, board, first, last;   // "iPhone3,1", "n90ap", "4.0", "7.1.2"
    int versions = 0;
};

// A family's devices, oldest first (the catalog's order).
std::vector<Product> ProductsOf(const std::string &prefix) {
    std::vector<Product> products;
    for (const auto &f : Catalog()) {
        if (f.productType.rfind(prefix, 0) != 0)
            continue;
        if (products.empty() || products.back().type != f.productType)
            products.push_back({f.productType, f.board, f.label});
        products.back().last = f.label;
        products.back().versions++;
    }
    return products;
}

std::string Range(const std::string &first, const std::string &last) { return "iOS " + first + (first == last ? "" : " to " + last); }

// A white card that can be clicked, which lifts a little under the mouse. Returns whether it was, and
// where it's drawn.
bool Card(const char *id, ImVec2 size, ImVec2 &min, ImVec2 &max) {
    const bool clicked = ImGui::InvisibleButton(id, size);
    min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) {
        min.y -= 3, max.y -= 3;
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const float rounding = ImGui::GetFontSize() * 0.7f;
    for (int i = 1; i <= (hovered ? 6 : 3); i++)   // its shadow
        draw->AddRectFilled(ImVec2(min.x - i, min.y), ImVec2(max.x + i, max.y + i + 1), IM_COL32(16, 24, 40, 12), rounding + i);
    GradientRect(draw, min, max, IM_COL32_WHITE, hovered ? IM_COL32(218, 236, 253, 255) : IM_COL32(240, 243, 247, 255), rounding);
    draw->AddRect(min, max, hovered ? IM_COL32(86, 150, 214, 255) : IM_COL32(165, 172, 183, 255), rounding, hovered ? 1.5f : 1);
    return clicked;
}

// Text centred between two sides.
void CenterText(ImDrawList *draw, ImFont *font, float size, float left, float right, float y, ImVec4 color, const std::string &text) {
    PutText(draw, font, size, ImVec2((left + right - TextSize(font, size, text).x) / 2, y), ImGui::ColorConvertFloat4ToU32(color), text);
}

// Adding a device, in three steps: iPhone, iPod touch or iPad, then the model, then its iOS version on
// a wheel. A preparation in progress (or just finished) takes over the page.
void App::AddDevicePage() {
    if (preparation_)
        PreparationProgress();
    else if (choosingVersion_)
        VersionPicker();
    else if (!family_.empty())
        DeviceGrid();
    else
        FamilyPicker();
}

void App::PreparationProgress() {
    const Preparation::Status status = preparation_->GetStatus();
    const Firmware &firmware = preparation_->Request().firmware;
    const float em = ImGui::GetFontSize();
    NavBar("Preparing " + firmware.Product());
    BeginPage("preparing", em * 40);
    const float art = std::max(em * 8, ImGui::GetContentRegionAvail().y - em * 12);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    DrawDevice(ImGui::GetWindowDrawList(), firmware.board, firmware.version, at, ImVec2(ImGui::GetContentRegionAvail().x, art), "iOS " + firmware.label);
    ImGui::Dummy(ImVec2(0, art));
    BeginCard("progress");
    ImGui::PushFont(g_boldFont, 0);
    ImGui::Text("%s, iOS %s%s", firmware.Product().c_str(), firmware.label.c_str(), preparation_->Request().jailbreak ? ", jailbroken" : "");
    ImGui::PopFont();
    ImGui::ProgressBar(float(status.fraction), ImVec2(-1, 0));
    WrappedText(status.failed ? status.error : status.step, status.failed ? kBad : kInk);
    bool done = false;
    if (!status.finished) {
        if (Button("Cancel"))
            preparation_->Cancel();
    } else if (status.failed) {
        done = Button("Back");
    } else {
        done = true;
        choosingVersion_ = false;
        Reload();
        settings_.selected = status.deviceId;
        settings_.Save();
        page_ = Page::Device;
        notice_ = "The new device is ready. Slide to start it.";
    }
    EndList();
    EndPage();
    if (done)
        preparation_.reset();   // last, as `firmware` is part of it
}

// Picks a device on the Add Device page and moves on to its versions, preselecting one that's
// tested if there is one, else the newest.
void App::ChooseProduct(const std::string &productType) {
    chosenProduct_ = productType;
    for (const Family &family : kFamilies)
        if (productType.rfind(family.prefix, 0) == 0)
            family_ = family.prefix;
    chosenFirmware_.clear();
    int index = 0, chosenIndex = 0;
    for (const auto &f : Catalog()) {
        if (f.productType != chosenProduct_)
            continue;
        if (chosenFirmware_.empty() || !FindFirmware(chosenFirmware_)->Tested()) {
            chosenFirmware_ = f.id;
            chosenIndex = index;
        }
        index++;
    }
    drum_ = Drum{float(chosenIndex), float(chosenIndex)};
    choosingVersion_ = !chosenFirmware_.empty();
    newName_.clear();
    localIpsw_.clear();
}

// The first step of Add Device: a card for each kind of device, with its oldest, middle and newest
// models.
void App::FamilyPicker() {
    NavBar("Add a Device");
    BeginPage("families", ImGui::GetFontSize() * 64);
    const float em = ImGui::GetFontSize(), gap = std::floor(em * 1.2f);
    Heading("What would you like to emulate?");
    const float width = std::floor((ImGui::GetContentRegionAvail().x - gap * 2) / 3), height = std::floor(std::min(width * 1.32f, em * 27));
    for (const Family &family : kFamilies) {
        if (&family != kFamilies)
            ImGui::SameLine(0, gap);
        const std::vector<Product> products = ProductsOf(family.prefix);
        ImVec2 min, max;
        if (Card(family.prefix, ImVec2(width, height), min, max))
            family_ = family.prefix;
        if (products.empty())
            continue;
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const float art = height - em * 5.6f, top = min.y + em * 0.9f, middle = (min.x + max.x) / 2;
        const Product &old = products.front(), &between = products[products.size() / 2], &latest = products.back();
        const bool wide = std::string(family.prefix) == "iPad";
        const float side = std::min(width * (wide ? 0.44f : 0.36f), art * 0.6f), centre = std::min(width * (wide ? 0.70f : 0.62f), art * 0.8f);
        DrawDevice(draw, old.board, old.first, ImVec2(min.x + width * 0.05f, top + art * 0.24f), ImVec2(side, art * 0.70f));
        DrawDevice(draw, latest.board, latest.last, ImVec2(max.x - width * 0.05f - side, top + art * 0.24f), ImVec2(side, art * 0.70f));
        DrawDevice(draw, between.board, "5.1", ImVec2(middle - centre / 2, top), ImVec2(centre, art));   // they all ran iOS 5
        std::string newest = old.last;
        for (const Product &product : products)
            if (IosOlderThan(newest, product.last))
                newest = product.last;
        CenterText(draw, g_boldFont, std::floor(em * 1.45f), min.x, max.x, max.y - em * 4.7f, kInk, family.name);
        CenterText(draw, nullptr, em, min.x, max.x, max.y - em * 2.9f, kDim, std::to_string(products.size()) + " models");
        CenterText(draw, nullptr, em, min.x, max.x, max.y - em * 1.7f, kDim, Range(old.first, newest));
    }
    ImGui::Dummy(ImVec2(0, gap));
    LightTouchImports();
    EndPage();
}

// The second step: every device of the chosen family, as cards.
void App::DeviceGrid() {
    const auto family = std::find_if(std::begin(kFamilies), std::end(kFamilies), [&](const Family &f) { return family_ == f.prefix; });
    if (NavBar(family->name, "", "Add a Device")) {
        family_.clear();
        return;
    }
    BeginPage("models");
    const float em = ImGui::GetFontSize(), gap = std::floor(em * 1.1f);
    const std::vector<Product> products = ProductsOf(family_);
    // As many in a row as fit, and centred when there are fewer.
    const float tile = std::floor(em * 12.2f), tall = std::floor(em * 17.5f), avail = ImGui::GetContentRegionAvail().x;
    const int perRow = std::max(1, int((avail + gap) / (tile + gap))), columns = std::min(perRow, int(products.size()));
    const float inset = std::max(0.0f, (avail - columns * (tile + gap) + gap) / 2);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + inset);
    Heading("Which " + std::string(family->name) + "?");
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    for (int i = 0; i < int(products.size()); i++) {
        const Product &product = products[i];
        if (i % perRow)
            ImGui::SameLine(0, gap);
        else
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + inset);
        ImVec2 min, max;
        if (Card(product.type.c_str(), ImVec2(tile, tall), min, max))
            ChooseProduct(product.type);
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const float text = max.y - em * 4.2f;
        DrawDevice(draw, product.board, product.last, ImVec2(min.x + em * 0.8f, min.y + em * 0.7f), ImVec2(tile - em * 1.6f, text - min.y - em * 1.1f));
        CenterText(draw, g_boldFont, em, min.x, max.x, text, kInk, ProductName(product.board));
        CenterText(draw, nullptr, std::floor(em * 0.92f), min.x, max.x, text + em * 1.3f, kDim, Range(product.first, product.last));
        CenterText(draw, nullptr, std::floor(em * 0.92f), min.x, max.x, text + em * 2.45f, kDim, std::to_string(product.versions) + (product.versions == 1 ? " version" : " versions"));
        if (Experimental(product.board)) {   // a tag in the card's corner
            const float size = std::floor(em * 0.78f);
            const ImVec2 words = TextSize(g_boldFont, size, "Experimental"), at(min.x + em * 0.4f, min.y + em * 0.4f), end(at.x + words.x + em * 0.8f, at.y + words.y + em * 0.35f);
            GradientRect(draw, at, end, IM_COL32(255, 196, 92, 255), IM_COL32(236, 138, 16, 255), em * 0.3f);
            draw->AddRect(at, end, IM_COL32(160, 88, 0, 255), em * 0.3f);
            PutText(draw, g_boldFont, size, ImVec2(at.x + em * 0.4f, at.y + em * 0.17f), IM_COL32_WHITE, "Experimental", IM_COL32(120, 60, 0, 160), true);
        }
    }
    ImGui::PopStyleVar();
    EndPage();
}

// Devices LightTouch already made can be brought over as they are.
void App::LightTouchImports() {
    const std::vector<fs::path> lightTouch = LightTouchDevices(devices_);
    if (lightTouch.empty())
        return;
    Heading("From LightTouch");
    BeginList("lighttouch");
    for (const auto &dir : lightTouch) {
        std::string name = PathText(dir.filename()), detail;
        try {
            Device device = OpenDevice(dir);
            name = device.name;
            detail = device.Product() + ", iOS " + device.Version();
        } catch (...) {
        }
        ImGui::PushID(PathText(dir).c_str());
        if (LinkRow(name.c_str(), detail, "Copy this device into the library.")) {
            try {
                Device device = ImportDevice(dir);
                Reload();
                settings_.selected = device.id;
                page_ = Page::Device;
                notice_ = "Imported " + device.name + ".";
            } catch (const std::exception &e) {
                error_ = e.what();
            }
        }
        ImGui::PopID();
    }
    EndList();
}

// The last step: the chosen device, a wheel of its iOS versions, and the options.
void App::VersionPicker() {
    std::vector<const Firmware *> versions;
    for (const auto &f : Catalog())
        if (f.productType == chosenProduct_)
            versions.push_back(&f);
    const auto family = std::find_if(std::begin(kFamilies), std::end(kFamilies), [&](const Family &f) { return family_ == f.prefix; });
    if (versions.empty() || NavBar(ProductName(versions[0]->board), "", family != std::end(kFamilies) ? family->name : "Back")) {
        choosingVersion_ = false;
        return;
    }
    int index = 0;
    for (size_t i = 0; i < versions.size(); i++)
        if (versions[i]->id == chosenFirmware_)
            index = int(i);

    // Left: the device, at the lock screen of the version on the wheel.
    BeginPage("versions", ImGui::GetFontSize() * 64);
    const float em = ImGui::GetFontSize(), width = ImGui::GetContentRegionAvail().x;
    ImGui::BeginChild("art", ImVec2(std::floor(width * 0.42f), 0), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    DrawDevice(ImGui::GetWindowDrawList(), versions[index]->board, versions[index]->version, ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail(),
               "iOS " + versions[index]->label);
    ImGui::EndChild();
    ImGui::SameLine(0, em);

    // Right: the wheel, then what the chosen version needs and the options.
    ImGui::BeginGroup();
    ImGui::BeginChild("choose", ImVec2(0, -em * 3.4f));
    std::vector<WheelRow> rows;
    for (const Firmware *f : versions)
        rows.push_back({"iOS " + f->label, f->build, f->Tested()});
    DrumPicker("versions", rows, index, drum_, ImGui::GetContentRegionAvail().x, 5);
    animating_ |= drum_.Moving();
    const Firmware *firmware = versions[index];
    chosenFirmware_ = firmware->id;
    ImGui::Spacing();
    if (Experimental(firmware->board))
        WrappedText(std::string("Experimental: this device is new here.") + (firmware->status == "experimental" ? " This version has been checked to start."
                                                                                                                 : " This version hasn't been tried: it may not start."), kWarn);
    else if (firmware->Tested())
        WrappedText("Runs well (tested by LightTouch).", kGood);
    else if (firmware->board == "n45ap" || firmware->board == "m68ap")
        WrappedText("Experimental: this device currently stops at a white screen after setup.", kWarn);
    else
        WrappedText("Not tested yet: it may or may not boot.", kWarn);
    ImGui::Spacing();

    const std::string noJailbreak = firmware->JailbreakUnavailable();
    bool jailbreak = jailbreak_ && noJailbreak.empty();
    BeginList("options");
    ImGui::BeginDisabled(!noJailbreak.empty());
    if (SwitchRow("Jailbreak", jailbreak, !noJailbreak.empty() ? noJailbreak : "Adds Cydia, apt, bash and root file access. Their files are downloaded while preparing."))
        jailbreak_ = jailbreak;
    ImGui::EndDisabled();
    if (LinkRow("Firmware", localIpsw_.empty() ? "Downloaded for you" : PathText(localIpsw_.filename()), "Use an IPSW file you already have."))
        localIpsw_ = ChooseFile(L"iOS firmware (*.ipsw)\0*.ipsw\0All files\0*.*\0");
    EndList();
    if (!noJailbreak.empty())
        Footer("Jailbreak: " + noJailbreak);
    BeginCard("name");
    ImGui::AlignTextToFramePadding();
    ImGui::PushFont(g_boldFont, 0);
    ImGui::TextUnformatted("Name");
    ImGui::PopFont();
    ImGui::SameLine(0, em);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##name", firmware->Product().c_str(), &newName_);
    EndList();
    BeginList("facts");
    InfoRow("Released", firmware->released);
    if (firmware->storageGb)
        InfoRow("Storage", std::to_string(firmware->storageGb) + " GB");
    InfoRow("Download", FormatBytes(firmware->bytes));
    InfoRow("Needed while preparing", FormatBytes(firmware->peakBytes));
    InfoRow("Takes afterwards", FormatBytes(firmware->preparedBytes));
    EndList();
    if (!firmware->sibling.empty())
        Footer("Also downloads the IPSW of " + firmware->sibling + ", for its data-protection setup.");
    if (NeedsBootrom(firmware->board))
        Footer("Also downloads this device's boot ROM.");
    ImGui::EndChild();
    if (Button("Prepare", ImVec2(ImGui::GetContentRegionAvail().x, em * 2.7f), Look::Primary)) {
        PrepareRequest request;
        request.firmware = *firmware;
        request.name = newName_;
        request.jailbreak = jailbreak;
        request.ipsw = localIpsw_;
        preparation_ = std::make_unique<Preparation>(request);
        newName_.clear();
    }
    ImGui::EndGroup();
    EndPage();
}

// Asks where to save a file with the standard Save dialog. Returns an empty path if cancelled.
fs::path ChooseSaveFile(const std::string &suggestedName) {
    wchar_t path[MAX_PATH * 2] = L"";
    wcsncpy(path, Widen(suggestedName).c_str(), MAX_PATH);
    OPENFILENAMEW dialog{sizeof dialog};
    dialog.lpstrFilter = L"All files\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = DWORD(std::size(path));
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    return GetSaveFileNameW(&dialog) ? fs::path(path) : fs::path();
}

std::string ParentPath(const std::string &path) {
    size_t slash = path.find_last_of('/', path.size() > 1 ? path.size() - 2 : 0);
    return slash == std::string::npos || slash == 0 ? "/" : path.substr(0, slash);
}

std::string ChildPath(const std::string &folder, const std::string &name) {
    return folder.back() == '/' ? folder + name : folder + "/" + name;
}

void App::DevRequest(Session &session, Json command, std::function<void(const Json &)> onSuccess) {
    DevPanel &panel = devPanels_[session.GetDevice().id];
    panel.busy++;
    const std::string id = session.GetDevice().id;
    session.Request(std::move(command), [this, id, onSuccess](const Json &reply) {
        DevPanel &panel = devPanels_[id];
        panel.busy--;
        if (reply.value("ok", false)) {
            panel.message.clear();
            if (onSuccess)
                onSuccess(reply.value("result", Json()));
        } else {
            panel.message = reply.value("error", "Failed");
        }
    });
}

void App::DevListFiles(const std::string &id, const std::string &path) {
    auto found = sessions_.find(id);
    if (found == sessions_.end())
        return;
    devPanels_[id].path = path;
    DevRequest(*found->second, {{"cmd", "files.list"}, {"path", path}},
               [this, id](const Json &result) {
                   devPanels_[id].files = result;
                   devPanels_[id].filesLoaded = true;
               });
}

void App::DevListApps(const std::string &id) {
    auto found = sessions_.find(id);
    if (found != sessions_.end())
        DevRequest(*found->second, {{"cmd", "apps.list"}}, [this, id](const Json &result) {
            devPanels_[id].apps = result;
            devPanels_[id].appsLoaded = true;
        });
}

// Installs files dropped on the window on the selected device: .ipa apps on any device, .deb
// packages on a jailbroken one (the worker refuses them otherwise). The worker does them in order.
void App::DropFiles(const std::vector<fs::path> &files) {
    for (const fs::path &file : files) {
        std::string extension = PathText(file.extension());
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return char(tolower(c)); });
        const Device *device = Selected();
        Session *session = device ? SessionFor(*device) : nullptr;
        if (extension != ".ipa" && extension != ".deb") {
            error_ = "Only .ipa and .deb files can be installed: " + PathText(file.filename());
        } else if (!device) {
            error_ = "Add a device first, then drop the file again.";
        } else if (!session || session->Stopping()) {
            error_ = "Start " + device->name + " first, then drop the file again.";
        } else {
            InstallDropped(*session, file, extension == ".deb");
        }
    }
}

// Shows how an install goes above the page, since the developer tools may be hidden.
void App::InstallDropped(Session &session, const fs::path &file, bool package) {
    const std::string id = session.GetDevice().id, device = session.GetDevice().name, name = PathText(file.filename());
    error_.clear();
    notice_ = device + ": installing " + name;
    session.progress.clear();
    devPanels_[id].drops++;
    session.Request({{"cmd", package ? "packages.install" : "apps.install"}, {package ? "deb" : "ipa", PathText(file)}},
                    [this, id, device, name](const Json &reply) {
                        DevPanel &panel = devPanels_[id];
                        panel.drops--;
                        panel.appsLoaded = false;   // the Apps tab reloads when it's next shown
                        if (reply.value("ok", false)) {
                            notice_ = name + " is installed on " + device + ".";
                        } else {
                            notice_.clear();
                            error_ = "Couldn't install " + name + " on " + device + ": " + reply.value("error", "it failed.");
                        }
                    });
}

void App::DeveloperPanel(Device &device, Session &session) {
    DevPanel &panel = devPanels_[device.id];
    const bool ready = session.state == "running" || session.state == "paused";
    ImGui::PushFont(g_boldFont, 0);
    ImGui::TextUnformatted("Developer tools");
    ImGui::PopFont();
    ImGui::SameLine();
    DimText(session.agent == 1 ? "guest tools running" : session.agent == 2 ? "guest tools not answering"
                                                                             : "guest tools starting...");
    if (panel.busy > 0) {
        ImGui::SameLine();
        ImGui::TextColored(kAccent, "working...");
    }
    if (!panel.message.empty())
        ImGui::TextColored(kBad, "%s", panel.message.c_str());
    if (!ready) {
        DimText("Available once iOS has started.");
        return;
    }
    if (!ImGui::BeginTabBar("devtabs"))
        return;

    // Info: what lockdown reports, plus the emulator's own facts.
    if (ImGui::BeginTabItem("Info")) {
        if (Button("Refresh") || panel.TimeToLoad(panel.infoLoaded))
            DevRequest(session, {{"cmd", "info"}}, [&panel](const Json &result) {
                panel.info = result;
                panel.infoLoaded = true;
            });
        ImGui::SameLine();
        if (Button("Kernel log"))
            ShellExecuteW(nullptr, L"open", L"notepad.exe", (device.State() / "serial.log").c_str(), nullptr, SW_SHOWNORMAL);
        Tooltip("The kernel's serial console output (state\\serial.log).");
        ImGui::SameLine();
        if (Button("Device folder"))
            ShellExecuteW(nullptr, L"open", device.dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (ImGui::BeginTable("info", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
            auto row = [](const std::string &key, const std::string &value) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextColored(kDim, "%s", key.c_str());
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", value.c_str());
            };
            row("Emulated machine", session.machine + ", " + std::to_string(session.screenWidth) + "x" +
                                        std::to_string(session.screenHeight));
            row("Root file access", device.Jailbroken() ? "yes (AFC2)" : "no (Media folder only)");
            if (panel.info.is_object()) {
                for (const auto &[key, value] : panel.info.items()) {
                    if (key == "ActivationPublicKey" || key == "DevicePublicKey" || key == "RootFileAccess")
                        continue;   // long and not useful to read
                    row(key, value.is_string() ? value.get<std::string>() : value.dump());
                }
            }
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }

    // Files: browse, download, upload, delete, rename, new folder.
    if (ImGui::BeginTabItem("Files")) {
        auto open = [&](const std::string &path) { DevListFiles(device.id, path); };
        if (panel.TimeToLoad(panel.filesLoaded))
            open(panel.path);
        if (Button("Up"))
            open(ParentPath(panel.path));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 13);
        if (ImGui::InputText("##path", &panel.path, ImGuiInputTextFlags_EnterReturnsTrue))
            open(panel.path);
        ImGui::SameLine();
        if (Button("Refresh"))
            open(panel.path);
        ImGui::SameLine();
        if (Button("Upload...")) {
            fs::path file = ChooseFile(L"All files\0*.*\0");
            if (!file.empty())
                DevRequest(session, {{"cmd", "files.upload"}, {"from", PathText(file)},
                                     {"path", ChildPath(panel.path, PathText(file.filename()))}},
                           [this, id = device.id, path = panel.path](const Json &) { DevListFiles(id, path); });
        }
        ImGui::SameLine();
        if (Button("New folder")) {
            panel.newName = "New Folder";
            ImGui::OpenPopup("New folder");
        }
        if (!device.Jailbroken())
            DimText("Without the jailbreak only the Media folder is reachable.");

        if (ImGui::BeginTable("files", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 5);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 9);
            ImGui::TableHeadersRow();
            std::string openPath;
            for (const auto &entry : panel.files) {
                const std::string name = entry.value("name", ""), type = entry.value("type", "file");
                const std::string path = ChildPath(panel.path, name);
                ImGui::PushID(name.c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const std::string label = (type == "folder" ? "[ ] " : type == "link" ? "->  " : "    ") + name +
                                          (type == "link" ? "  -> " + entry.value("target", "") : "");
                if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) &&
                    ImGui::IsMouseDoubleClicked(0) && type != "file")
                    openPath = path;   // links usually point at folders; listing one that doesn't just fails
                ImGui::TableNextColumn();
                if (type == "file")
                    DimText(FormatBytes(entry.value("size", uint64_t(0))));
                ImGui::TableNextColumn();
                if (type == "file" && SmallButton("Save")) {
                    fs::path to = ChooseSaveFile(name);
                    if (!to.empty())
                        DevRequest(session, {{"cmd", "files.download"}, {"path", path}, {"to", PathText(to)}},
                                   [this, to](const Json &) { notice_ = "Saved " + PathText(to); });
                }
                ImGui::SameLine();
                if (SmallButton("Rename")) {
                    panel.target = path;
                    panel.newName = name;
                    ImGui::OpenPopup("Rename item");
                }
                ImGui::SameLine();
                if (SmallButton("Delete")) {
                    panel.target = path;
                    ImGui::OpenPopup("Delete item");
                }
                if (ImGui::BeginPopupModal("Rename item", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::InputText("New name", &panel.newName);
                    if (Button("Rename")) {
                        DevRequest(session, {{"cmd", "files.rename"}, {"path", panel.target},
                                             {"to", ChildPath(panel.path, panel.newName)}},
                                   [this, id = device.id, folder = panel.path](const Json &) { DevListFiles(id, folder); });
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (Button("Cancel"))
                        ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
                if (ImGui::BeginPopupModal("Delete item", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::Text("Delete %s%s?", panel.target.c_str(), type == "folder" ? " and everything in it" : "");
                    if (Button("Delete")) {
                        DevRequest(session, {{"cmd", "files.delete"}, {"path", panel.target}},
                                   [this, id = device.id, folder = panel.path](const Json &) { DevListFiles(id, folder); });
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (Button("Cancel"))
                        ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
            if (!openPath.empty())
                open(openPath);
        }
        if (ImGui::BeginPopupModal("New folder", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::InputText("Name", &panel.newName);
            if (Button("Create")) {
                DevRequest(session, {{"cmd", "files.mkdir"}, {"path", ChildPath(panel.path, panel.newName)}},
                           [this, id = device.id, folder = panel.path](const Json &) { DevListFiles(id, folder); });
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (Button("Cancel"))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::EndTabItem();
    }

    // Apps: what's installed, open one, install an .ipa.
    if (ImGui::BeginTabItem("Apps")) {
        auto refresh = [&] { DevListApps(device.id); };
        if (panel.TimeToLoad(panel.appsLoaded))
            refresh();
        if (Button("Refresh"))
            refresh();
        ImGui::SameLine();
        if (Button("Install .ipa...")) {
            fs::path ipa = ChooseFile(L"iOS apps (*.ipa)\0*.ipa\0All files\0*.*\0");
            if (!ipa.empty()) {
                panel.installStatus = "Starting the install of " + PathText(ipa.filename());
                DevRequest(session, {{"cmd", "apps.install"}, {"ipa", PathText(ipa)}}, [this, id = device.id, ipa](const Json &) {
                    devPanels_[id].installStatus = PathText(ipa.filename()) + " is installed.";
                    DevListApps(id);
                });
            }
        }
        Tooltip("Unsigned apps work too: AppSync is part of every prepared device.\n"
                "You can also drop an .ipa, or a .deb on a jailbroken device, on the window.");
        if (!session.progress.empty() && panel.busy > 0)
            panel.installStatus = session.progress;
        if (!panel.installStatus.empty())
            DimText(panel.installStatus);
        if (ImGui::BeginTable("apps", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("App", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Bundle ID", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 3.5f);
            ImGui::TableHeadersRow();
            for (const auto &app : panel.apps) {
                const std::string bundle = app.value("bundle", "");
                ImGui::PushID(bundle.c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%s", app.value("name", "").c_str());
                ImGui::SameLine();
                DimText(app.value("version", "") + (app.value("type", "") == "User" ? "" : "  system"));
                ImGui::TableNextColumn();
                DimText(bundle);
                ImGui::TableNextColumn();
                if (SmallButton("Open"))
                    DevRequest(session, {{"cmd", "apps.launch"}, {"bundle", bundle}}, nullptr);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }

    // Terminal: commands run as root through the guest agent (a shell on jailbroken devices).
    if (ImGui::BeginTabItem("Terminal")) {
        DimText(device.Jailbroken() ? "Runs as root through /bin/sh. More tools (Core Utilities, OpenSSH...) come from Cydia."
                                    : "Runs a program as root: give its full path (no shell without the jailbreak).");
        ImGui::BeginChild("output", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_HorizontalScrollbar);
        ImGui::TextUnformatted(panel.terminal.c_str());
        if (panel.scrollTerminal) {
            ImGui::SetScrollHereY(1.0f);
            panel.scrollTerminal = false;
        }
        ImGui::EndChild();
        ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 4);
        bool run = ImGui::InputTextWithHint("##command", "e.g. ls -la /var/mobile", &panel.command,
                                            ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        run |= Button("Run");
        if (run && !panel.command.empty()) {
            panel.terminal += "# " + panel.command + "\n";
            panel.scrollTerminal = true;
            DevRequest(session, {{"cmd", "shell"}, {"command", panel.command}, {"sh", device.Jailbroken()}},
                       [&panel](const Json &r) {
                           panel.terminal += r.value("output", "");
                           if (int status = r.value("status", 0); status != 0)
                               panel.terminal += "(exit status " + std::to_string(status) + ")\n";
                           panel.scrollTerminal = true;
                       });
            panel.command.clear();
            ImGui::SetKeyboardFocusHere(-1);
        }
        ImGui::EndTabItem();
    }

    // Logs: the live system log, filtered.
    if (ImGui::BeginTabItem("Logs")) {
        if (ImGui::Checkbox("Capture the system log", &panel.syslogOn))
            DevRequest(session, {{"cmd", "syslog"}, {"on", panel.syslogOn}}, nullptr);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
        ImGui::InputTextWithHint("##filter", "filter", &panel.filter);
        ImGui::SameLine();
        if (Button("Clear"))
            session.syslog.clear();
        ImGui::BeginChild("log", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
        for (const auto &line : session.syslog)
            if (panel.filter.empty() || line.find(panel.filter) != std::string::npos)
                ImGui::TextUnformatted(line.c_str());
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20)
            ImGui::SetScrollHereY(1.0f);   // follow new lines while at the bottom
        ImGui::EndChild();
        ImGui::EndTabItem();
    }

    // SSH: a local port forwarded to the device over USB.
    if (ImGui::BeginTabItem("SSH")) {
        ImGui::TextWrapped("Forward a port on this computer to the device's SSH port (22) over the USB cable, "
                           "like iproxy. Only this computer can connect.");
        ImGui::BeginDisabled(panel.forwardOn);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
        ImGui::InputInt("Local port", &panel.port, 0);
        ImGui::EndDisabled();
        if (ImGui::Checkbox("Forward", &panel.forwardOn))
            DevRequest(session, {{"cmd", "forward"}, {"on", panel.forwardOn}, {"port", panel.port}, {"devicePort", 22}},
                       nullptr);
        if (panel.forwardOn) {
            const std::string ssh = "ssh -oHostKeyAlgorithms=+ssh-rsa root@localhost -p " + std::to_string(panel.port);
            ImGui::TextUnformatted("Connect with:");
            ImGui::TextColored(kAccent, "%s", ssh.c_str());
            ImGui::SameLine();
            if (SmallButton("Copy"))
                ImGui::SetClipboardText(ssh.c_str());
            DimText("The default password is alpine (change it with passwd).");
        }
        ImGui::Spacing();
        DimText("Needs OpenSSH, from Cydia: turn Internet on, open Cydia, search for OpenSSH and install it.");
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void App::ClosingOverlay() {
    ImGui::OpenPopup("Shutting Down");
    if (BeginAlert("Shutting Down")) {
        AlertText(sessions_.size() == 1 ? "Waiting for iOS to stop." : "Waiting for " + std::to_string(sessions_.size()) + " devices to stop.");
        if (AlertButtons({{"Quit Now", Look::Danger}}) == 0)
            for (auto &[id, session] : sessions_)
                session->Kill();
        Tooltip("The devices will check their storage next time.");
        EndAlert();
    }
}

// Asks before forcing off a device that is shutting down. It goes away by itself if the device
// finishes shutting down meanwhile.
void App::ForceOffOverlay() {
    auto found = sessions_.find(forceOffId_);
    ImGui::OpenPopup("Force Power Off?");
    if (BeginAlert("Force Power Off?")) {
        bool done = found == sessions_.end();
        if (!done) {
            AlertText("iOS will check its storage next time it starts.");
            const int clicked = AlertButtons({{"Cancel", Look::Glass}, {"Force Off", Look::Danger}});
            if (clicked == 1)
                found->second->ForceOff();
            done = clicked >= 0;
        }
        if (done) {
            forceOffId_.clear();
            ImGui::CloseCurrentPopup();
        }
        EndAlert();
    }
}

// ---- Save states -----------------------------------------------------------------------------

std::string SlotLabel(const std::string &name) { return name == kQuickSlot ? "Quick save" : name; }

// ImGui centres a modal only the first time, and the window may have gone fullscreen since.
void CenterNextPopup() {
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
}

// When a slot was saved, in this computer's time: "2026-11-04 14:03".
std::string SlotTime(int64_t savedAt) {
    const std::time_t time = std::time_t(savedAt);
    std::tm local{};
    char text[32] = "";
    if (localtime_s(&local, &time) == 0)
        std::strftime(text, sizeof text, "%Y-%m-%d %H:%M", &local);
    return text;
}

// F5 saves the device on screen over its quick save, and F9 loads that. They follow the hardware
// shortcuts' rule: they take Ctrl while the keys do something else (Typing and Controls modes).
void App::SaveStateKeys(Device *device, Session *session) {
    const ImGuiIO &io = ImGui::GetIO();
    if (!device || closing_ || io.WantTextInput || editorPopup_ || AnyPopupOpen() ||
        io.KeyCtrl != settings_.ShortcutsTakeCtrl() || io.KeyAlt || io.KeyShift)
        return;
    if (session && ImGui::IsKeyPressed(ImGuiKey_F5, false))
        SaveSlot(*session, kQuickSlot);
    if (ImGui::IsKeyPressed(ImGuiKey_F9, false)) {
        if (fs::exists(device->Snapshot(kQuickSlot)))
            AskLoad(*device, kQuickSlot);
        else
            ShowToast("There's no quick save yet");
    }
}

// Saves the running device to a slot. The guest stands still until the worker answers (Toast shows
// "Saving…"), and the slot it replaces stays whole until the new one is complete.
void App::SaveSlot(Session &session, const std::string &name) {
    if ((session.state != "running" && session.state != "paused") || session.saving)
        return;
    const Device &device = session.GetDevice();
    session.saving = true;
    session.Request({{"cmd", "snapshot.save"}, {"name", name}, {"landscape", OrientationOf(device) == Orientation::Landscape}},
                    [this, id = device.id, deviceName = device.name, name](const Json &reply) {
                        const auto found = sessions_.find(id);
                        if (found != sessions_.end())
                            found->second->saving = false;
                        if (reply.value("ok", false))
                            ShowToast("Saved: " + SlotLabel(name));
                        else
                            error_ = "Couldn't save " + deviceName + ": " + reply.value("error", "it failed.");
                    });
}

// The Save state button's popup: the quick save, or a new named slot.
void App::SaveStatePopup(Session &session) {
    if (!ImGui::BeginPopup("Save state"))
        return;
    if (Button("Quick save", ImVec2(ImGui::GetFontSize() * 16, 0))) {
        SaveSlot(session, kQuickSlot);
        ImGui::CloseCurrentPopup();
    }
    Tooltip(("Saves over the last quick save (" + settings_.Shortcut("F5") + ").").c_str());
    if (ImGui::IsWindowAppearing())
        ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
    bool done = ImGui::InputTextWithHint("##name", "Name a new save state", &slotName_, ImGuiInputTextFlags_EnterReturnsTrue);
    const bool valid = ValidSlotName(slotName_);
    const bool exists = valid && fs::exists(session.GetDevice().Snapshot(slotName_));
    done |= Button(exists ? "Replace" : "Save", valid);
    if (done && valid) {
        SaveSlot(session, slotName_);
        slotName_.clear();
        ImGui::CloseCurrentPopup();
    }
    if (exists) {
        ImGui::SameLine();
        DimText("One already has this name");
    }
    ImGui::EndPopup();
}

void App::OpenSlots(const Device &device) {
    slotsFor_ = device.id;
    slots_ = ListSaveStates(device);
    renamingSlot_.clear();
}

void App::CloseSlots() {
    slotsFor_.clear();
    slots_.clear();
    for (auto &[key, texture] : slotPictures_)
        texture.Release();
    slotPictures_.clear();
}

// A slot's thumbnail, read the first time it's shown. Its id is 0 if it has none.
const Texture &App::SlotPicture(const SaveState &slot) {
    const std::string key = slot.name + "/" + std::to_string(slot.savedAt);
    const auto found = slotPictures_.find(key);
    if (found != slotPictures_.end())
        return found->second;
    Texture &texture = slotPictures_[key];
    std::vector<uint8_t> pixels;
    int width = 0, height = 0;
    if (ReadPng(slot.Thumbnail(), pixels, width, height))
        texture.Upload(pixels, width, height, true);
    return texture;
}

// One slot in the list: its picture, what it is, and Load, Rename and Delete. `changed` asks for the
// list to be read again.
void App::SlotRow(const Device &device, const SaveState &slot, bool &changed) {
    ImGui::PushID(slot.name.c_str());
    const float box = ImGui::GetFontSize() * 6.5f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(box, box));
    ImDrawList *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, ImVec2(at.x + box, at.y + box), IM_COL32(28, 30, 36, 255), 6);
    const Texture &picture = SlotPicture(slot);
    if (picture.id) {
        const bool turned = picture.width > picture.height;
        const ImVec2 upright = turned ? ImVec2(float(picture.height), float(picture.width))
                                      : ImVec2(float(picture.width), float(picture.height));
        const ImVec2 shown = slot.landscape ? ImVec2(upright.y, upright.x) : upright;
        ImVec2 min, max;
        FitRect(at, ImVec2(box, box), shown.x / shown.y, min, max);
        DrawPanel(draw, picture, min, ImVec2(max.x - min.x, max.y - min.y),
                  slot.landscape ? Orientation::Landscape : Orientation::Portrait, turned);
    }
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (renamingSlot_ == slot.name) {
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
        const bool done = ImGui::InputText("##rename", &slotName_, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (Button("Save") || done) {
            try {
                if (slotName_ != slot.name)
                    RenameSaveState(slot, slotName_);
                renamingSlot_.clear();
                changed = true;
            } catch (const std::exception &e) {
                error_ = e.what();
                renamingSlot_.clear();
            }
        }
        ImGui::SameLine();
        if (Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            renamingSlot_.clear();
    } else {
        ImGui::PushFont(g_boldFont, 0);
        ImGui::TextUnformatted(SlotLabel(slot.name).c_str());
        ImGui::PopFont();
    }
    DimText(SlotTime(slot.savedAt) + "   " + FormatBytes(slot.bytes) + "   " + (slot.landscape ? "Landscape" : "Portrait"));
    const bool compatible = slot.engine == EngineVersion();
    if (!compatible)
        ImGui::TextColored(kWarn, "Made by another version of the engine: it can't be loaded.");

    const Session *session = SessionFor(device);
    const bool busy = session && (session->saving || session->state == "loading");
    const bool recording = session && session->recording;
    if (Button("Load", compatible && !busy && !recording))
        AskLoad(device, slot.name);
    if (recording)
        Tooltip("Stop the recording first: loading a save state would lose it.");
    ImGui::SameLine();
    if (Button("Rename", !busy && renamingSlot_.empty())) {
        renamingSlot_ = slot.name;
        slotName_ = slot.name;
    }
    ImGui::SameLine();
    if (Button("Delete", !busy))
        ImGui::OpenPopup("delete");
    if (ImGui::BeginPopup("delete")) {
        ImGui::Text("Delete %s?", SlotLabel(slot.name).c_str());
        if (Button("Delete")) {
            try {
                DeleteSaveState(slot);
            } catch (const std::exception &e) {
                error_ = e.what();
            }
            changed = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (Button("Cancel"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::EndGroup();
    ImGui::PopID();
}

// The list of a device's save states, opened by Load state (or Save states..., while it's stopped).
void App::SaveStatesPopup() {
    const auto device = std::find_if(devices_.begin(), devices_.end(), [&](const Device &d) { return d.id == slotsFor_; });
    if (device == devices_.end()) {
        CloseSlots();
        return;
    }
    if (!ImGui::IsPopupOpen("Save states"))
        ImGui::OpenPopup("Save states");
    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowSize(ImVec2(font * 34, font * 36), ImGuiCond_Appearing);
    CenterNextPopup();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const bool open = ImGui::BeginPopupModal("Save states", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar();
    if (!open)
        return;
    NavBar("Save States", device->name);
    ImGui::BeginChild("body", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::BeginChild("slots", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() - font * 0.5f));
    bool changed = false;
    uint64_t total = 0;
    for (const SaveState &slot : slots_) {
        SlotRow(*device, slot, changed);
        ImGui::Separator();
        total += slot.bytes;
    }
    if (slots_.empty()) {
        ImGui::Dummy(ImVec2(0, font));
        ImGui::TextWrapped("No save states yet. While the device runs, Save in the bar under it or %s saves one.",
                           settings_.Shortcut("F5").c_str());
    }
    ImGui::EndChild();
    if (changed)
        slots_ = ListSaveStates(*device);
    DimText(std::to_string(slots_.size()) + (slots_.size() == 1 ? " save state, " : " save states, ") + FormatBytes(total));
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ButtonWidth("Close"));
    // Esc belongs to whatever is open inside the list, first.
    const bool canEscape = renamingSlot_.empty() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    bool closed = Button("Close") || (canEscape && ImGui::IsKeyPressed(ImGuiKey_Escape, false));
    ConfirmLoadPopup();
    const bool loading = slotsFor_.empty();   // the load went ahead
    ImGui::EndChild();
    if (loading) {
        closed = false;
        ImGui::CloseCurrentPopup();
    }
    if (closed) {
        ImGui::CloseCurrentPopup();
        CloseSlots();
    }
    ImGui::EndPopup();
}

// Asks before a load, unless this slot can't be loaded, which it says instead. A load has to end the
// session, so what can't go ahead is turned down here, while there's still a session to keep.
void App::AskLoad(const Device &device, const std::string &name) {
    const Session *session = SessionFor(device);
    if (session && (session->saving || session->state == "loading"))
        return;
    try {
        if (session && session->recording)
            throw std::runtime_error("Stop the recording first: loading a save state would lose it.");
        SaveState slot = ReadSaveState(device.Snapshot(name));
        CheckSaveState(slot);
        askLoad_ = std::move(slot);
        askLoadDevice_ = device.id;
    } catch (const std::exception &e) {
        error_ = device.name + ": " + e.what();
        if (fullscreen_)
            ShowToast(e.what());
    }
}

// "Your current progress will be lost": Enter or Load go ahead, Esc or Cancel don't.
void App::ConfirmLoadPopup() {
    if (askLoad_.name.empty())
        return;
    if (!ImGui::IsPopupOpen("Load State?"))
        ImGui::OpenPopup("Load State?");
    if (!BeginAlert("Load State?"))
        return;
    AlertText(SlotLabel(askLoad_.name) + ", saved " + SlotTime(askLoad_.savedAt) + ".\nYour current progress will be lost.");
    const int clicked = AlertButtons({{"Cancel", Look::Glass}, {"Load", Look::Primary}});
    const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    const bool load = clicked == 1 || enter;
    const bool cancel = clicked == 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (load || cancel) {
        const SaveState slot = std::move(askLoad_);
        askLoad_ = {};
        ImGui::CloseCurrentPopup();
        if (load) {
            CloseSlots();
            for (const Device &device : devices_)
                if (device.id == askLoadDevice_)
                    LoadSlot(device, slot);
        }
    }
    EndAlert();
}

// Replaces the device's state with a slot's. The engine can only restore as it starts, so a running
// worker ends at once, without shutting iOS down (the state it would keep is being replaced). The new
// worker copies the slot and restores it. Internet, the proxy and sound stay as they are now.
void App::LoadSlot(const Device &device, const SaveState &slot) {
    SessionOptions options = NewSessionOptions();
    options.loadState = slot.folder;
    if (Session *running = SessionFor(device)) {
        options.internet = running->internet;
        options.webProxy = running->webProxy;
        options.muted = running->muted;
        if (heldDevice_ == device.id)
            ReleaseHeldInput();
        sessions_.erase(device.id);
        textures_[device.id].Release();
        textures_.erase(device.id);
        keymaps_.erase(device.id);
    }
    devPanels_.erase(device.id);   // its requests went with the worker
    interrupted_.erase(device.id);
    if (slot.landscape)
        orientations_[device.id] = Orientation::Landscape;
    else
        orientations_.erase(device.id);
    Launch(device, options);
}

// A load was cut short, so the device's storage is incomplete and it can't start. Offers the way out.
void App::InterruptedLoadPopup() {
    const Device *device = nullptr;
    std::string name;
    for (auto it = interrupted_.begin(); it != interrupted_.end() && !device;) {
        const auto found = std::find_if(devices_.begin(), devices_.end(), [&](const Device &d) { return d.id == *it; });
        if (found != devices_.end())
            name = InterruptedLoad(*found);
        if (found == devices_.end() || name.empty()) {
            it = interrupted_.erase(it);
        } else if (SessionFor(*found)) {
            ++it;   // being loaded now
        } else {
            device = &*found;
        }
    }
    if (!device)
        return;
    if (!ImGui::IsPopupOpen("Load Interrupted"))
        ImGui::OpenPopup("Load Interrupted");
    if (!BeginAlert("Load Interrupted"))
        return;
    AlertText("Loading " + SlotLabel(name) + " on " + device->name + " didn't finish. Its storage was only partly copied, so it can't start until "
              "it's loaded again or erased.\nErasing also deletes this device's save states.");
    bool usable = false;
    SaveState slot;
    try {
        slot = ReadSaveState(device->Snapshot(name));
        CheckSaveState(slot);
        usable = true;
    } catch (const std::exception &) {
        // the slot went, or an engine update left it behind: only Erase is left
    }
    const auto buttons = std::vector<std::pair<std::string, Look>>{{"Later", Look::Glass}, {"Erase", Look::Danger}, {"Load Again", Look::Primary}};
    const int clicked = AlertButtons(usable ? buttons : std::vector(buttons.begin(), buttons.end() - 1));
    if (clicked >= 0)
        ImGui::CloseCurrentPopup();
    if (clicked == 2) {
        LoadSlot(*device, slot);
    } else if (clicked == 1) {
        try {
            EraseDevice(*device);
            notice_ = device->name + " was erased.";
        } catch (const std::exception &e) {
            error_ = e.what();
        }
        interrupted_.erase(device->id);
    } else if (clicked == 0) {
        interrupted_.erase(device->id);
    }
    EndAlert();
}

// The save-state popups that can stand alone. Frame calls this while nothing else asks for attention.
void App::SaveStateOverlays() {
    if (!slotsFor_.empty())
        SaveStatesPopup();
    else if (!askLoad_.name.empty())
        ConfirmLoadPopup();
    else
        InterruptedLoadPopup();
}

void App::ShowToast(const std::string &text) {
    toast_ = text;
    toastUntil_ = ImGui::GetTime() + 3;
}

// A short message at the top of the window, over everything, so it shows in fullscreen too and moves
// nothing: "Saving…" and "Loading…" while they last, then the last toast for a few seconds.
void App::Toast() {
    const Device *device = page_ == Page::Device ? Selected() : nullptr;
    const Session *session = device ? SessionFor(*device) : nullptr;
    std::string text;
    if (session && session->saving)
        text = "Saving…";
    else if (session && session->state == "loading")
        text = "Loading…";
    else if (ImGui::GetTime() < toastUntil_)
        text = toast_;
    if (text.empty())
        return;
    animating_ = true;   // so it goes away on time with nothing else on screen moving
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    const ImVec2 size = ImGui::CalcTextSize(text.c_str());
    const float padX = ImGui::GetFontSize(), padY = ImGui::GetFontSize() * 0.5f;
    const ImVec2 min(viewport->Pos.x + (viewport->Size.x - size.x) / 2 - padX, viewport->Pos.y + ImGui::GetFontSize());
    const ImVec2 max(min.x + size.x + padX * 2, min.y + size.y + padY * 2);
    ImDrawList *draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(min, max, IM_COL32(18, 18, 20, 235), (max.y - min.y) / 2);
    draw->AddText(ImVec2(min.x + padX, min.y + padY), IM_COL32(240, 240, 240, 255), text.c_str());
}

// ---- Window and OpenGL -----------------------------------------------------------------------

// For testing the UI where nobody watches the screen: IOS_EMULATOR_UI_START=1 starts the selected
// device (IOS_EMULATOR_UI_FULLSCREEN=1 also shows it fullscreen, IOS_EMULATOR_UI_LANDSCAPE=1 turns
// it, IOS_EMULATOR_UI_DEVTOOLS=1 shows the developer tools without saving that,
// IOS_EMULATOR_UI_EDITOR=1 opens the controls editor), IOS_EMULATOR_UI_PAGE=add
// opens the Add Device page (IOS_EMULATOR_UI_PRODUCT=<iPhone, iPod or iPad> goes straight to those models,
// and =<product type>, e.g. iPhone3,1, to that device's versions), =settings and =help those pages,
// IOS_EMULATOR_UI_DATA=<folder> picks a new data folder, IOS_EMULATOR_UI_DROP=<file> drops that file on the window after
// IOS_EMULATOR_UI_DROP_AFTER seconds (default 1), and IOS_EMULATOR_UI_SHOT=<file.png> saves the
// window after IOS_EMULATOR_UI_SHOT_AFTER seconds (default 5) and closes the app.
// IOS_EMULATOR_UI_SLOTS=1 opens the selected device's save states, IOS_EMULATOR_UI_SAVE_AFTER=<s>
// quick saves after that many seconds, and IOS_EMULATOR_UI_ASK_LOAD_AFTER=<s> does what F9 does.
// IOS_EMULATOR_UI_GAMEPAD=<key>,<seconds>[,<analog>] holds a controller key, named as in keymap.json
// (e.g. GamepadLStickRight), that long and that far (default 1), starting
// IOS_EMULATOR_UI_GAMEPAD_AFTER seconds in (default 1). It works with any window in front.
std::string EnvText(const char *name) {
    const char *value = getenv(name);
    return value ? value : "";
}

// A controller key held down for testing (IOS_EMULATOR_UI_GAMEPAD), since nothing outside can fake XInput.
struct TestGamepad {
    ImGuiKey key = ImGuiKey_None;
    double from = 0, to = 0;   // seconds after the start
    float analog = 1;

    // From "<key>,<seconds>[,<analog>]" and the seconds to wait.
    TestGamepad(const std::string &text, double after) : from(after) {
        char name[64] = "";
        double seconds = 0;
        if (sscanf(text.c_str(), "%63[^,],%lf,%f", name, &seconds, &analog) >= 2)
            key = KeyNamed(name);
        to = from + seconds;
        g_testGamepad = key != ImGuiKey_None;
    }

    // Each frame, after the backend has read the real controller, so this has the last word. ImGui
    // wipes the controller's keys unless the backend says it has one, and it says so only if it does.
    void Feed(double now) const {
        if (key == ImGuiKey_None)
            return;
        const bool down = now >= from && now < to;
        ImGuiIO &io = ImGui::GetIO();
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        io.AddKeyAnalogEvent(key, down, down ? analog : 0);
    }
};

// Posts what Windows sends the window when a file is dropped on it (for IOS_EMULATOR_UI_DROP).
void PostDrop(HWND hwnd, const std::string &file) {
    const std::wstring path = Widen(file);
    // A DROPFILES header, then the paths, the last one followed by an extra NUL.
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t));
    auto *drop = static_cast<DROPFILES *>(GlobalLock(memory));
    drop->pFiles = sizeof(DROPFILES);
    drop->fWide = TRUE;
    memcpy(drop + 1, path.c_str(), path.size() * sizeof(wchar_t));
    GlobalUnlock(memory);
    PostMessageW(hwnd, WM_DROPFILES, reinterpret_cast<WPARAM>(memory), 0);
}

void SaveWindowPicture(const fs::path &path, int width, int height) {
    std::vector<uint8_t> rgba(size_t(width) * height * 4), bgra(rgba.size());
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    for (int y = 0; y < height; y++)   // OpenGL's rows run bottom-up
        for (int x = 0; x < width; x++) {
            const uint8_t *from = &rgba[(size_t(height - 1 - y) * width + x) * 4];
            uint8_t *to = &bgra[(size_t(y) * width + x) * 4];
            to[0] = from[2], to[1] = from[1], to[2] = from[0], to[3] = 255;
        }
    WritePng(path, bgra.data(), width, height);
}

App *g_app = nullptr;
int g_width = 1280, g_height = 820;

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, message, wParam, lParam))
        return true;
    switch (message) {
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            g_width = LOWORD(lParam);
            g_height = HIWORD(lParam);
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU)   // Alt is for two-finger touches, not the window menu
            return 0;
        break;
    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(wParam);
        std::vector<fs::path> files(DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0));
        for (UINT i = 0; i < files.size(); i++) {
            std::wstring path(DragQueryFileW(drop, i, nullptr, 0), L'\0');
            DragQueryFileW(drop, i, path.data(), UINT(path.size() + 1));
            files[i] = path;
        }
        DragFinish(drop);
        if (g_app)
            g_app->DropFiles(files);
        return 0;
    }
    case WM_CLOSE:
        if (g_app)
            g_app->RequestClose();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

// Fullscreen: the window loses its frame and covers its monitor. Leaving puts it back as it was
// (size, position, maximized or not).
void SetFullscreen(HWND hwnd, bool on) {
    static WINDOWPLACEMENT before = {sizeof before};
    if (on) {
        GetWindowPlacement(hwnd, &before);
        MONITORINFO monitor = {sizeof monitor};
        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
        const RECT &area = monitor.rcMonitor;
        SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(hwnd, HWND_TOP, area.left, area.top, area.right - area.left, area.bottom - area.top,
                     SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        SetWindowLongW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPlacement(hwnd, &before);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
}

// The app's own log (the workers keep theirs) goes to <data>\logs\app.log. Called again when the data
// folder changes. The file can be deleted while it's open, so the old folder can go.
void OpenAppLog() {
    static HANDLE log = nullptr;
    static const bool redirected = GetFileType(GetStdHandle(STD_ERROR_HANDLE)) != FILE_TYPE_UNKNOWN;   // to a console or a file
    std::error_code ignored;
    fs::create_directories(DataDir() / "logs", ignored);
    if (log && log != INVALID_HANDLE_VALUE)
        CloseHandle(log);
    log = CreateFileW((DataDir() / "logs" / "app.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS,
                      FILE_ATTRIBUTE_NORMAL, nullptr);
    if (!redirected)
        SetStdHandle(STD_ERROR_HANDLE, log);
}

}  // namespace

int RunUi() {
    OpenAppLog();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSEXW windowClass = {sizeof windowClass, CS_OWNDC, WindowProc, 0, 0, GetModuleHandleW(nullptr)};
    windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    windowClass.lpszClassName = L"iOSEmulator";
    RegisterClassExW(&windowClass);
    const float scale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    HWND hwnd = CreateWindowW(windowClass.lpszClassName, L"iOS Emulator", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                              CW_USEDEFAULT, int(1280 * scale), int(860 * scale), nullptr, nullptr,
                              windowClass.hInstance, nullptr);
    DragAcceptFiles(hwnd, TRUE);   // .ipa and .deb files dropped on the window install (App::DropFiles)

    // A plain OpenGL context for the window (Dear ImGui's OpenGL 3 backend draws with it).
    HDC dc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR format = {sizeof format, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
                                    PFD_TYPE_RGBA, 32};
    SetPixelFormat(dc, ChoosePixelFormat(dc, &format), &format);
    HGLRC gl = wglCreateContext(dc);
    wglMakeCurrent(dc, gl);
    using SwapInterval = BOOL(WINAPI *)(int);
    if (auto swapInterval = reinterpret_cast<SwapInterval>(wglGetProcAddress("wglSwapIntervalEXT")))
        swapInterval(1);   // draw at the display's refresh rate

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;   // nothing to remember about window layout
    SetupTheme(scale);
    ImGui_ImplWin32_InitForOpenGL(hwnd);
    ImGui_ImplOpenGL3_Init();

    int result = 0;
    {
        App app;
        g_app = &app;
        const std::string shot = EnvText("IOS_EMULATOR_UI_SHOT");
        const double shotAfter = EnvText("IOS_EMULATOR_UI_SHOT_AFTER").empty() ? 5.0 : atof(EnvText("IOS_EMULATOR_UI_SHOT_AFTER").c_str());
        std::string drop = EnvText("IOS_EMULATOR_UI_DROP");
        const double dropAfter = EnvText("IOS_EMULATOR_UI_DROP_AFTER").empty() ? 1.0 : atof(EnvText("IOS_EMULATOR_UI_DROP_AFTER").c_str());
        const TestGamepad gamepad(EnvText("IOS_EMULATOR_UI_GAMEPAD"),
                                  EnvText("IOS_EMULATOR_UI_GAMEPAD_AFTER").empty() ? 1.0 : atof(EnvText("IOS_EMULATOR_UI_GAMEPAD_AFTER").c_str()));
        const uint64_t started = NowNs();
        if (EnvText("IOS_EMULATOR_UI_START") == "1")
            app.StartSelected();
        if (EnvText("IOS_EMULATOR_UI_FULLSCREEN") == "1")
            app.EnterFullscreen();
        if (EnvText("IOS_EMULATOR_UI_PAGE") == "add")
            app.ShowAddDevice();
        if (EnvText("IOS_EMULATOR_UI_PAGE") == "settings")
            app.ShowSettings();
        if (EnvText("IOS_EMULATOR_UI_PAGE") == "help")
            app.ShowHelp();
        if (!EnvText("IOS_EMULATOR_UI_DATA").empty())
            app.AskDataFolder(DataFolderFor(Widen(EnvText("IOS_EMULATOR_UI_DATA"))));
        if (!EnvText("IOS_EMULATOR_UI_PRODUCT").empty())
            app.ShowAddDevice(EnvText("IOS_EMULATOR_UI_PRODUCT"));
        if (EnvText("IOS_EMULATOR_UI_LANDSCAPE") == "1")
            app.SetLandscape();
        if (EnvText("IOS_EMULATOR_UI_DEVTOOLS") == "1")
            app.ShowDevTools(true);
        if (EnvText("IOS_EMULATOR_UI_EDITOR") == "1")
            app.ShowEditor();
        if (EnvText("IOS_EMULATOR_UI_SLOTS") == "1")
            app.ShowSaveStates();
        const std::string saveAfter = EnvText("IOS_EMULATOR_UI_SAVE_AFTER"), askLoadAfter = EnvText("IOS_EMULATOR_UI_ASK_LOAD_AFTER");
        bool shotTaken = false, fullscreen = false, saved = saveAfter.empty(), asked = askLoadAfter.empty();
        while (!app.Finished()) {
            // Idle politely: with no device running, wait for input (or a periodic refresh).
            if (!app.Busy())
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 250, QS_ALLINPUT);
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
                if (message.message == WM_QUIT)
                    app.RequestClose();
            }
            if (!drop.empty() && (NowNs() - started) / 1e9 > dropAfter) {
                PostDrop(hwnd, drop);
                drop.clear();
            }
            if (IsIconic(hwnd) && !app.Busy()) {
                Sleep(50);
                continue;
            }
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplWin32_NewFrame();
            gamepad.Feed((NowNs() - started) / 1e9);
            ImGui::NewFrame();
            if (!saved && (NowNs() - started) / 1e9 > atof(saveAfter.c_str())) {
                app.QuickSave();
                saved = true;
            }
            if (!asked && (NowNs() - started) / 1e9 > atof(askLoadAfter.c_str())) {
                app.AskQuickLoad();
                asked = true;
            }
            app.Frame();
            if (app.Fullscreen() != fullscreen) {
                fullscreen = app.Fullscreen();
                SetFullscreen(hwnd, fullscreen);
            }
            ImGui::Render();
            glViewport(0, 0, g_width, g_height);
            glClearColor(0.78f, 0.81f, 0.84f, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if (!shot.empty() && !shotTaken && (NowNs() - started) / 1e9 > shotAfter) {
                SaveWindowPicture(fs::path(Widen(shot)), g_width, g_height);
                shotTaken = true;
                app.RequestClose();
            }
            SwapBuffers(dc);
        }
        g_app = nullptr;
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(gl);
    ReleaseDC(hwnd, dc);
    DestroyWindow(hwnd);
    return result;
}
