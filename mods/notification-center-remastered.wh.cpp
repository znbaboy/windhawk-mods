// ==WindhawkMod==
// @id              notification-center-remastered
// @name            Notification Center Remastered
// @description     Notification center with app groups newest at the bottom, calendar-style cards and in-panel settings
// @version         1.12.4
// @author          znbaboy
// @github          https://github.com/znbaboy
// @include         ShellExperienceHost.exe
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -lole32 -loleaut32 -lruntimeobject -ldwmapi -lcomctl32 -lgdiplus -lwinmm
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Notification Center Remastered

> ⚠️ 100% vibe coded with Claude.

A cleaner Windows 11 notification center, native look kept.

![Notification center](https://raw.githubusercontent.com/znbaboy/windhawk-mods/notification-center-remastered-assets/panel.png)

- **Newest at the bottom**: the newest app's notifications sit at the bottom,
  next to the bar. A stack opens downward below its newest card, which stays
  in place.
- **Calendar-style cards**: same colors and outline as the calendar (light
  and dark theme); a stack's later cards are indented with an accent rail.
- **Flip through stacks**: one card of a stack at a time, with arrows, a
  "1 / 5" count and a dismiss button (can be turned off).
- **Smooth dismissals**: the other cards glide into place.
- **Bar above the calendar** with "Do not disturb is on" in its title and a
  small "No new notifications" pill when empty.
- **Calendar events** (off by default): click a date to add, edit or delete
  events; dates with events get dots. Optional time and reminder, sent as
  "Windows Calendar" with Windows' own snooze and your choice of sound.
- **No accidental dismissals**: middle-click doesn't dismiss.
- **Focus hidden** under the calendar (can be turned off).
- **Settings in the panel**: the gear next to the calendar's arrow.

| Settings | Event reminder |
|---|---|
| ![Settings](https://raw.githubusercontent.com/znbaboy/windhawk-mods/notification-center-remastered-assets/settings.png) | ![Event reminder](https://raw.githubusercontent.com/znbaboy/windhawk-mods/notification-center-remastered-assets/reminder.png) |

## Notes
- If nothing changes after installing, end **ShellExperienceHost.exe** in
  Task Manager once.
- The mod also loads into **explorer.exe**, only to schedule event reminders
  (the notification center runs sandboxed and can't).
- Reminders are dropped if the PC is off at their time.
*/
// ==/WindhawkModReadme==

#include <xamlom.h>
#include <ocidl.h>
#include <Unknwn.h>
#include <combaseapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <cstdlib>

#include <commctrl.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <mmsystem.h>
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>
#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#undef GetCurrentTime

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Automation.Peers.h>
#include <winrt/Windows.UI.Xaml.Automation.Provider.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Data.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Media.Animation.h>
#include <winrt/Windows.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <winrt/Windows.System.h>

namespace wf = winrt::Windows::Foundation;
namespace wfc = winrt::Windows::Foundation::Collections;
namespace wuc = winrt::Windows::UI::Core;
namespace wux = winrt::Windows::UI::Xaml;
namespace wuxc = winrt::Windows::UI::Xaml::Controls;
namespace wuxd = winrt::Windows::UI::Xaml::Data;
namespace wuxi = winrt::Windows::UI::Xaml::Input;

namespace wuxm = winrt::Windows::UI::Xaml::Media;
namespace wuxap = winrt::Windows::UI::Xaml::Automation::Peers;
namespace wuxapr = winrt::Windows::UI::Xaml::Automation::Provider;
namespace wucomp = winrt::Windows::UI::Composition;

struct {
    int gap;
    bool hideFocus;
    bool carousel;
    bool events;
} g_settings;

std::atomic<bool> g_initialized;
thread_local bool g_reportCompositionDiagAsDisabled;

void OnElementAdded(wf::IInspectable const& element, PCWSTR type);

////////////////////////////////////////////////////////////////////////////////
// Helpers

void* Identity(wf::IInspectable const& obj) {
    if (!obj) {
        return nullptr;
    }
    return winrt::get_abi(obj.as<wf::IUnknown>());
}

HMODULE GetCurrentModuleHandle() {
    HMODULE module;
    if (!GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           L"", &module)) {
        return nullptr;
    }
    return module;
}

////////////////////////////////////////////////////////////////////////////////
// Time label parsing. All times are local FILETIME ticks (100 ns).

constexpr int64_t kMinute = 60LL * 10000000LL;
constexpr int64_t kDay = 24LL * 60LL * kMinute;

int64_t TicksFromSystemTime(SYSTEMTIME st) {
    FILETIME ft;
    if (!SystemTimeToFileTime(&st, &ft)) {
        return 0;
    }
    return ((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

int64_t NowTicks() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return TicksFromSystemTime(st);
}

int64_t MidnightTicks(int daysAgo) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    st.wHour = st.wMinute = st.wSecond = st.wMilliseconds = 0;
    return TicksFromSystemTime(st) - daysAgo * kDay;
}

int TodayDayOfWeek() {  // 0 = Sunday
    SYSTEMTIME st;
    GetLocalTime(&st);
    return st.wDayOfWeek;
}

std::wstring Normalize(std::wstring_view in) {
    std::wstring out;
    for (wchar_t c : in) {
        if (c == 0x200E || c == 0x200F || c == 0x202A || c == 0x202C) {
            continue;  // Direction marks used in formatted dates.
        }
        if (c == 0x00A0 || c == 0x202F || c == 0x2009 || c == L'\t') {
            c = L' ';
        }
        if (c == L' ' && (out.empty() || out.back() == L' ')) {
            continue;
        }
        out += (wchar_t)towlower(c);
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L',')) {
        out.pop_back();
    }
    return out;
}

std::wstring LocaleString(LCTYPE type) {
    WCHAR buf[80];
    if (!GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, type, buf, ARRAYSIZE(buf))) {
        return L"";
    }
    return Normalize(buf);
}

// Returns 0..6 (Sunday = 0) or -1.
int ParseWeekday(std::wstring_view s) {
    static const PCWSTR kEnglish[] = {L"sunday",    L"monday",   L"tuesday",
                                      L"wednesday", L"thursday", L"friday",
                                      L"saturday"};
    for (int i = 0; i < 7; i++) {
        std::wstring_view full = kEnglish[i];
        if (s == full || s == full.substr(0, 3)) {
            return i;
        }
        // LOCALE_SDAYNAME1 is Monday.
        int localeIndex = (i + 6) % 7;
        if (s == LocaleString(LOCALE_SDAYNAME1 + localeIndex) ||
            s == LocaleString(LOCALE_SABBREVDAYNAME1 + localeIndex)) {
            return i;
        }
    }
    return -1;
}

int ParseMonth(std::wstring_view s) {
    static const PCWSTR kEnglish[] = {L"january", L"february", L"march",
                                      L"april",   L"may",      L"june",
                                      L"july",    L"august",   L"september",
                                      L"october", L"november", L"december"};
    for (int i = 0; i < 12; i++) {
        std::wstring_view full = kEnglish[i];
        if (s == full || s == full.substr(0, 3)) {
            return i + 1;
        }
        if (s == LocaleString(LOCALE_SMONTHNAME1 + i) ||
            s == LocaleString(LOCALE_SABBREVMONTHNAME1 + i)) {
            return i + 1;
        }
    }
    return 0;
}

bool ParseTimeOfDay(std::wstring_view s, int64_t* offset) {
    size_t i = 0;
    auto readNumber = [&](int maxDigits, int* value) {
        int digits = 0;
        *value = 0;
        while (i < s.size() && iswdigit(s[i]) && digits < maxDigits) {
            *value = *value * 10 + (s[i] - L'0');
            i++;
            digits++;
        }
        return digits > 0;
    };

    int hour, minute;
    if (!readNumber(2, &hour) || i >= s.size() || s[i] != L':') {
        return false;
    }
    i++;
    size_t minuteStart = i;
    if (!readNumber(2, &minute) || i - minuteStart != 2) {
        return false;
    }
    if (i < s.size() && s[i] == L':') {  // Optional seconds.
        i++;
        int seconds;
        if (!readNumber(2, &seconds)) {
            return false;
        }
    }
    while (i < s.size() && s[i] == L' ') {
        i++;
    }

    std::wstring suffix;
    for (; i < s.size(); i++) {
        if (s[i] != L'.' && s[i] != L' ') {
            suffix += s[i];
        }
    }

    if (!suffix.empty()) {
        std::wstring am = LocaleString(LOCALE_S1159);
        std::wstring pm = LocaleString(LOCALE_S2359);
        std::erase(am, L'.');
        std::erase(pm, L'.');
        bool isAm = suffix == L"am" || suffix == L"a" || suffix == am;
        bool isPm = suffix == L"pm" || suffix == L"p" || suffix == pm;
        if (!isAm && !isPm) {
            return false;
        }
        if (hour < 1 || hour > 12) {
            return false;
        }
        hour = (hour % 12) + (isPm ? 12 : 0);
    }

    if (hour > 23 || minute > 59) {
        return false;
    }
    *offset = (hour * 60LL + minute) * kMinute;
    return true;
}

// Midnight of the day a day label names, or 0.
int64_t ParseDay(std::wstring_view s) {
    if (s == L"today" || s.empty()) {
        return MidnightTicks(0);
    }
    if (s == L"yesterday") {
        return MidnightTicks(1);
    }

    int weekday = ParseWeekday(s);
    if (weekday >= 0) {
        int daysAgo = (TodayDayOfWeek() - weekday + 7) % 7;
        return MidnightTicks(daysAgo == 0 ? 7 : daysAgo);
    }

    // Split into number and word tokens.
    std::vector<int> numbers;
    int month = 0;
    std::wstring token;
    auto flush = [&]() {
        if (token.empty()) {
            return;
        }
        if (iswdigit(token[0])) {
            numbers.push_back(_wtoi(token.c_str()));
        } else if (int m = ParseMonth(token)) {
            month = m;
        } else if (ParseWeekday(token) < 0) {
            numbers.push_back(-1);  // Unknown word, give up below.
        }
        token.clear();
    };
    for (wchar_t c : s) {
        if (c == L'/' || c == L'-' || c == L'.' || c == L' ' || c == L',') {
            flush();
        } else {
            token += c;
        }
    }
    flush();

    if (std::find(numbers.begin(), numbers.end(), -1) != numbers.end()) {
        return 0;
    }

    SYSTEMTIME now;
    GetLocalTime(&now);
    int year = 0, day = 0;

    if (month) {
        for (int n : numbers) {
            if (n > 31) {
                year = n;
            } else if (!day) {
                day = n;
            }
        }
    } else if (numbers.size() == 2 || numbers.size() == 3) {
        // Field order from the short date format, e.g. "M/d/yyyy".
        std::wstring fmt = LocaleString(LOCALE_SSHORTDATE);
        size_t pm = fmt.find(L'm'), pd = fmt.find(L'd'), py = fmt.find(L'y');
        if (pm == std::wstring::npos || pd == std::wstring::npos) {
            return 0;
        }
        std::vector<std::pair<size_t, wchar_t>> order = {{pm, L'm'},
                                                         {pd, L'd'}};
        if (numbers.size() == 3) {
            order.push_back({py == std::wstring::npos ? fmt.size() : py, L'y'});
        }
        std::sort(order.begin(), order.end());
        for (size_t k = 0; k < order.size(); k++) {
            int n = numbers[k];
            switch (order[k].second) {
                case L'm':
                    month = n;
                    break;
                case L'd':
                    day = n;
                    break;
                case L'y':
                    year = n < 100 ? 2000 + n : n;
                    break;
            }
        }
    } else {
        return 0;
    }

    if (month < 1 || month > 12 || day < 1 || day > 31) {
        return 0;
    }

    bool yearGiven = year != 0;
    if (!yearGiven) {
        year = now.wYear;
    }

    SYSTEMTIME st = {};
    st.wYear = (WORD)year;
    st.wMonth = (WORD)month;
    st.wDay = (WORD)day;
    int64_t ticks = TicksFromSystemTime(st);
    if (!yearGiven && ticks > MidnightTicks(0)) {
        st.wYear--;
        ticks = TicksFromSystemTime(st);
    }
    return ticks;
}

// Parses a whole time label. Returns 0 if it isn't one.
int64_t ParseTimeLabel(std::wstring_view raw) {
    std::wstring s = Normalize(raw);
    if (s.empty() || s.size() > 40) {
        return 0;
    }
    if (s == L"now" || s == L"just now") {
        return NowTicks();
    }

    // "[day part] h:mm [am/pm]"
    size_t colon = s.find(L':');
    if (colon != std::wstring::npos) {
        size_t start = colon;
        while (start > 0 && iswdigit(s[start - 1])) {
            start--;
        }
        int64_t offset;
        if (start == colon || !ParseTimeOfDay(s.substr(start), &offset)) {
            return 0;
        }
        std::wstring dayPart = s.substr(0, start);
        while (!dayPart.empty() &&
               (dayPart.back() == L' ' || dayPart.back() == L',')) {
            dayPart.pop_back();
        }
        int64_t midnight = ParseDay(dayPart);
        if (!midnight) {
            return 0;
        }
        int64_t ticks = midnight + offset;
        if (dayPart.empty() && ticks > NowTicks() + kMinute) {
            ticks -= kDay;  // Just after midnight.
        }
        return ticks;
    }

    // Day only: sort as the end of that day.
    int64_t midnight = ParseDay(s);
    return midnight ? midnight + kDay - 1 : 0;
}

struct TimeLabel {
    int64_t ticks = 0;
    wuxc::TextBlock textBlock{nullptr};
    std::vector<wuxc::TextBlock> all;  // Every time label (some are hidden).
};

bool IsDayOnly(int64_t ticks);

// A full time ("Saturday 11:43 PM") Windows may keep in a screen-reader name
// or tooltip, for labels that only show a day.
int64_t PreciseTimeFrom(wux::DependencyObject const& node) {
    auto tryText = [](winrt::hstring const& text) -> int64_t {
        if (text.empty() || text.size() > 200) {
            return 0;
        }
        // Try the whole text, then each comma-separated part.
        int64_t t = ParseTimeLabel(text);
        if (t && !IsDayOnly(t)) {
            return t;
        }
        std::wstring s(text);
        size_t start = 0;
        while (start < s.size()) {
            size_t comma = s.find(L',', start);
            std::wstring part =
                s.substr(start, comma == std::wstring::npos ? std::wstring::npos
                                                            : comma - start);
            t = ParseTimeLabel(part);
            if (t && !IsDayOnly(t)) {
                return t;
            }
            if (comma == std::wstring::npos) {
                break;
            }
            start = comma + 1;
        }
        return 0;
    };
    if (auto t =
            tryText(wux::Automation::AutomationProperties::GetName(node))) {
        return t;
    }
    if (auto tip = wuxc::ToolTipService::GetToolTip(node)) {
        if (auto str =
                tip.try_as<winrt::Windows::Foundation::IPropertyValue>()) {
            if (str.Type() ==
                winrt::Windows::Foundation::PropertyType::String) {
                if (auto t = tryText(str.GetString())) {
                    return t;
                }
            }
        }
    }
    return 0;
}

// Elements the mod adds to cards (tagged "nc-...").
bool IsOurs(wux::DependencyObject const& node) {
    auto fe = node.try_as<wux::FrameworkElement>();
    if (!fe || !fe.Tag()) {
        return false;
    }
    auto tag = winrt::unbox_value_or<winrt::hstring>(fe.Tag(), L"");
    return std::wstring_view(tag).starts_with(L"nc-");
}

TimeLabel ReadTimeLabel(wux::DependencyObject const& root) {
    TimeLabel named, unnamed;
    int64_t precise = 0;
    int visited = 0;

    std::vector<wux::DependencyObject> stack{root};
    while (!stack.empty() && visited < 400) {
        auto node = stack.back();
        stack.pop_back();
        visited++;

        if (IsOurs(node)) {
            continue;  // E.g. "1 / 16" (read as a date).
        }
        if (!precise) {
            precise = PreciseTimeFrom(node);
        }
        if (auto tb = node.try_as<wuxc::TextBlock>()) {
            int64_t ticks = ParseTimeLabel(tb.Text());
            if (ticks && !IsDayOnly(ticks) && !precise) {
                precise = ticks;  // A hidden copy with the time, maybe.
            }
            if (ticks) {
                named.all.push_back(tb);
                std::wstring name = Normalize(tb.Name());
                if (!named.ticks && name.find(L"time") != std::wstring::npos) {
                    named.ticks = ticks;
                    named.textBlock = tb;
                }
                if (!unnamed.ticks) {
                    unnamed.ticks = ticks;
                    unnamed.textBlock = tb;
                }
            }
            continue;
        }

        int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
        for (int i = count - 1; i >= 0; i--) {
            stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
        }
    }
    if (!named.ticks) {
        named.ticks = unnamed.ticks;
        named.textBlock = unnamed.textBlock;
    }
    // Use the exact time when the visible label only gives a day, as long as
    // it's the same day.
    if (named.ticks && IsDayOnly(named.ticks) && precise &&
        precise / kDay == named.ticks / kDay) {
        named.ticks = precise;
    }
    return named;
}

bool IsDayOnly(int64_t ticks) {
    return (ticks + 1) % kDay == 0;  // ParseTimeLabel's end-of-day marker.
}

// "12:05 AM" today, "Nov 28, 12:05 AM" other days, "Nov 28, 2025, ..." other
// years. Without a time: "Nov 28".
std::wstring FormatTime(int64_t ticks, bool withTime) {
    FILETIME ft{(DWORD)(ticks & 0xFFFFFFFF), (DWORD)(ticks >> 32)};
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(&ft, &st)) {
        return L"";
    }
    SYSTEMTIME now;
    GetLocalTime(&now);

    WCHAR time[64] = L"";
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr,
                    time, ARRAYSIZE(time));
    if (withTime && ticks >= MidnightTicks(0)) {
        return time;
    }

    WCHAR date[64] = L"";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st,
                    st.wYear == now.wYear ? L"MMM d" : L"MMM d, yyyy", date,
                    ARRAYSIZE(date), nullptr);
    std::wstring result = date;
    if (withTime) {
        result += L", ";
        result += time;
    }
    return result;
}

////////////////////////////////////////////////////////////////////////////////
// Focus section

struct FocusEntry {
    winrt::weak_ref<wux::FrameworkElement> element;
    int64_t token;
};
thread_local std::vector<FocusEntry> t_focusEntries;

void HideFocus(wux::FrameworkElement const& element) {
    for (auto& entry : t_focusEntries) {
        if (auto e = entry.element.get(); e && e == element) {
            return;
        }
    }

    element.Visibility(wux::Visibility::Collapsed);
    int64_t token = element.RegisterPropertyChangedCallback(
        wux::UIElement::VisibilityProperty(),
        [](wux::DependencyObject const& sender,
           wux::DependencyProperty const&) {
            try {
                auto e = sender.as<wux::UIElement>();
                if (e.Visibility() != wux::Visibility::Collapsed) {
                    e.Visibility(wux::Visibility::Collapsed);
                }
            } catch (...) {
            }
        });
    t_focusEntries.push_back({winrt::make_weak(element), token});
    Wh_Log(L"Focus section hidden");
}

void RestoreFocus() {
    for (auto& entry : t_focusEntries) {
        if (auto e = entry.element.get()) {
            e.UnregisterPropertyChangedCallback(
                wux::UIElement::VisibilityProperty(), entry.token);
            e.ClearValue(wux::UIElement::VisibilityProperty());
        }
    }
    t_focusEntries.clear();
}

////////////////////////////////////////////////////////////////////////////////
// The list shows our own copy of Windows' groups, in reverse order.

// One of our groups: Windows' app group (the header binds to Group()) with
// its notifications, newest last.
struct OneItemGroup
    : winrt::implements<OneItemGroup, wuxd::ICollectionViewGroup> {
    OneItemGroup(wf::IInspectable group, wf::IInspectable const& item)
        : m_group(std::move(group)) {
        m_items.Append(item);
    }

    wf::IInspectable Group() { return m_group; }
    wfc::IObservableVector<wf::IInspectable> GroupItems() { return m_items; }

    wf::IInspectable m_group;
    wfc::IObservableVector<wf::IInspectable> m_items =
        winrt::single_threaded_observable_vector<wf::IInspectable>();
};

// Minimal grouped collection view over our items and groups.
struct FlatView : winrt::implements<FlatView,
                                    wuxd::ICollectionView,
                                    wfc::IObservableVector<wf::IInspectable>,
                                    wfc::IVector<wf::IInspectable>,
                                    wfc::IIterable<wf::IInspectable>> {
    using Vec = wfc::IObservableVector<wf::IInspectable>;

    // Changes are published as whole resets (see RaiseReset), so the list
    // never sees the items and the groups out of step with each other.
    FlatView(Vec items, Vec groups)
        : m_items(std::move(items)), m_groups(std::move(groups)) {
        m_itemsToken = m_items.VectorChanged(
            [this](Vec const&, wfc::IVectorChangedEventArgs const& args) {
                if (m_forward) {
                    m_vectorChanged(*this, args);
                }
            });
    }
    ~FlatView() { m_items.VectorChanged(m_itemsToken); }

    bool m_forward = true;  // Off while applying a reset.
    winrt::event_token m_itemsToken{};

    struct ResetArgs
        : winrt::implements<ResetArgs, wfc::IVectorChangedEventArgs> {
        wfc::CollectionChange CollectionChange() {
            return wfc::CollectionChange::Reset;
        }
        uint32_t Index() { return 0; }
    };

    void RaiseReset() { m_vectorChanged(*this, winrt::make<ResetArgs>()); }

    // IIterable / IVector
    wfc::IIterator<wf::IInspectable> First() { return m_items.First(); }
    wf::IInspectable GetAt(uint32_t i) { return m_items.GetAt(i); }
    uint32_t Size() { return m_items.Size(); }
    wfc::IVectorView<wf::IInspectable> GetView() { return m_items.GetView(); }
    bool IndexOf(wf::IInspectable const& v, uint32_t& index) {
        return m_items.IndexOf(v, index);
    }
    void SetAt(uint32_t i, wf::IInspectable const& v) { m_items.SetAt(i, v); }
    void InsertAt(uint32_t i, wf::IInspectable const& v) {
        m_items.InsertAt(i, v);
    }
    void RemoveAt(uint32_t i) { m_items.RemoveAt(i); }
    void Append(wf::IInspectable const& v) { m_items.Append(v); }
    void RemoveAtEnd() { m_items.RemoveAtEnd(); }
    void Clear() { m_items.Clear(); }
    uint32_t GetMany(uint32_t start, winrt::array_view<wf::IInspectable> out) {
        return m_items.GetMany(start, out);
    }
    void ReplaceAll(winrt::array_view<wf::IInspectable const> v) {
        m_items.ReplaceAll(v);
    }

    // IObservableVector
    winrt::event_token VectorChanged(
        wfc::VectorChangedEventHandler<wf::IInspectable> const& h) {
        return m_vectorChanged.add(h);
    }
    void VectorChanged(winrt::event_token const& t) noexcept {
        m_vectorChanged.remove(t);
    }

    // ICollectionView
    Vec CollectionGroups() { return m_groups; }
    wf::IInspectable CurrentItem() {
        return m_current >= 0 && m_current < (int32_t)Size() ? GetAt(m_current)
                                                             : nullptr;
    }
    int32_t CurrentPosition() { return m_current; }
    bool HasMoreItems() { return false; }
    bool IsCurrentAfterLast() { return m_current >= (int32_t)Size(); }
    bool IsCurrentBeforeFirst() { return m_current < 0; }
    bool MoveCurrentTo(wf::IInspectable const& item) {
        uint32_t i;
        if (item && m_items.IndexOf(item, i)) {
            return MoveCurrentToPosition((int32_t)i);
        }
        return MoveCurrentToPosition(-1);
    }
    bool MoveCurrentToPosition(int32_t index) {
        if (index < -1 || index >= (int32_t)Size()) {
            return false;
        }
        if (index != m_current) {
            m_current = index;
            m_currentChanged(*this, nullptr);
        }
        return true;
    }
    bool MoveCurrentToFirst() { return MoveCurrentToPosition(Size() ? 0 : -1); }
    bool MoveCurrentToLast() {
        return MoveCurrentToPosition((int32_t)Size() - 1);
    }
    bool MoveCurrentToNext() { return MoveCurrentToPosition(m_current + 1); }
    bool MoveCurrentToPrevious() {
        return m_current > 0 && MoveCurrentToPosition(m_current - 1);
    }
    wf::IAsyncOperation<wuxd::LoadMoreItemsResult> LoadMoreItemsAsync(
        uint32_t) {
        throw winrt::hresult_not_implemented();
    }
    winrt::event_token CurrentChanged(
        wf::EventHandler<wf::IInspectable> const& h) {
        return m_currentChanged.add(h);
    }
    void CurrentChanged(winrt::event_token const& t) noexcept {
        m_currentChanged.remove(t);
    }
    winrt::event_token CurrentChanging(
        wuxd::CurrentChangingEventHandler const& h) {
        return m_currentChanging.add(h);
    }
    void CurrentChanging(winrt::event_token const& t) noexcept {
        m_currentChanging.remove(t);
    }

    Vec m_items;
    Vec m_groups;
    int32_t m_current = -1;
    winrt::event<wfc::VectorChangedEventHandler<wf::IInspectable>>
        m_vectorChanged;
    winrt::event<wf::EventHandler<wf::IInspectable>> m_currentChanged;
    winrt::event<wuxd::CurrentChangingEventHandler> m_currentChanging;
};

struct ItemInfo {
    wf::IInspectable item{nullptr};
    int64_t ticks = 0;   // 0 = unknown.
    bool known = false;  // Label already read.
};

////////////////////////////////////////////////////////////////////////////////
// Card look helpers. Work on whichever element type draws the card.

struct Look {
    wuxm::Brush background{nullptr};
    wuxm::Brush border{nullptr};
    wux::Thickness thickness{};
    wux::CornerRadius radius{};
};

bool IsVisibleBrush(wuxm::Brush const& brush) {
    if (!brush) {
        return false;
    }
    if (auto solid = brush.try_as<wuxm::SolidColorBrush>()) {
        return solid.Color().A > 0 && brush.Opacity() > 0;
    }
    return brush.Opacity() > 0;
}

bool GetLook(wux::FrameworkElement const& e, Look& look) {
    if (auto c = e.try_as<wuxc::Control>()) {
        look = {c.Background(), c.BorderBrush(), c.BorderThickness(),
                c.CornerRadius()};
    } else if (auto g = e.try_as<wuxc::Grid>()) {
        look = {g.Background(), g.BorderBrush(), g.BorderThickness(),
                g.CornerRadius()};
    } else if (auto b = e.try_as<wuxc::Border>()) {
        look = {b.Background(), b.BorderBrush(), b.BorderThickness(),
                b.CornerRadius()};
    } else if (auto cp = e.try_as<wuxc::ContentPresenter>()) {
        look = {cp.Background(), cp.BorderBrush(), cp.BorderThickness(),
                cp.CornerRadius()};
    } else if (auto sp = e.try_as<wuxc::StackPanel>()) {
        look = {sp.Background(), sp.BorderBrush(), sp.BorderThickness(),
                sp.CornerRadius()};
    } else {
        return false;
    }
    return IsVisibleBrush(look.background);
}

// Sets only what's non-null / requested.
bool SetLook(wux::FrameworkElement const& e,
             wuxm::Brush const& background,
             wuxm::Brush const& border,
             wux::Thickness thickness,
             wux::CornerRadius radius) {
    auto apply = [&](auto const& x) {
        if (background) {
            x.Background(background);
            x.BorderBrush(border);
        }
        x.BorderThickness(thickness);
        x.CornerRadius(radius);
    };
    if (auto c = e.try_as<wuxc::Control>()) {
        apply(c);
    } else if (auto g = e.try_as<wuxc::Grid>()) {
        apply(g);
    } else if (auto b = e.try_as<wuxc::Border>()) {
        apply(b);
    } else if (auto cp = e.try_as<wuxc::ContentPresenter>()) {
        apply(cp);
    } else if (auto sp = e.try_as<wuxc::StackPanel>()) {
        apply(sp);
    } else {
        return false;
    }
    return true;
}

void ClearLook(wux::FrameworkElement const& e, bool brushes) {
    auto clear = [&](wux::DependencyProperty const& bg,
                     wux::DependencyProperty const& bb,
                     wux::DependencyProperty const& bt,
                     wux::DependencyProperty const& cr) {
        if (brushes) {
            e.ClearValue(bg);
            e.ClearValue(bb);
        }
        e.ClearValue(bt);
        e.ClearValue(cr);
    };
    if (e.try_as<wuxc::Control>()) {
        clear(wuxc::Control::BackgroundProperty(),
              wuxc::Control::BorderBrushProperty(),
              wuxc::Control::BorderThicknessProperty(),
              wuxc::Control::CornerRadiusProperty());
    } else if (e.try_as<wuxc::Grid>()) {
        clear(wuxc::Panel::BackgroundProperty(),
              wuxc::Grid::BorderBrushProperty(),
              wuxc::Grid::BorderThicknessProperty(),
              wuxc::Grid::CornerRadiusProperty());
    } else if (e.try_as<wuxc::Border>()) {
        clear(wuxc::Border::BackgroundProperty(),
              wuxc::Border::BorderBrushProperty(),
              wuxc::Border::BorderThicknessProperty(),
              wuxc::Border::CornerRadiusProperty());
    } else if (e.try_as<wuxc::ContentPresenter>()) {
        clear(wuxc::ContentPresenter::BackgroundProperty(),
              wuxc::ContentPresenter::BorderBrushProperty(),
              wuxc::ContentPresenter::BorderThicknessProperty(),
              wuxc::ContentPresenter::CornerRadiusProperty());
    } else if (e.try_as<wuxc::StackPanel>()) {
        clear(wuxc::Panel::BackgroundProperty(),
              wuxc::StackPanel::BorderBrushProperty(),
              wuxc::StackPanel::BorderThicknessProperty(),
              wuxc::StackPanel::CornerRadiusProperty());
    }
}

// Depth-first search for an element by runtime class name.
wux::FrameworkElement FindByClass(wux::DependencyObject const& root,
                                  std::wstring_view className,
                                  int maxNodes = 300) {
    std::vector<wux::DependencyObject> stack{root};
    while (!stack.empty() && maxNodes-- > 0) {
        auto node = stack.back();
        stack.pop_back();
        if (std::wstring_view(winrt::get_class_name(node)) == className) {
            return node.try_as<wux::FrameworkElement>();
        }
        int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
        for (int i = count - 1; i >= 0; i--) {
            stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
        }
    }
    return nullptr;
}

wux::FrameworkElement FindByName(wux::DependencyObject const& root,
                                 std::wstring_view name,
                                 int maxNodes = 400) {
    std::vector<wux::DependencyObject> stack{root};
    while (!stack.empty() && maxNodes-- > 0) {
        auto node = stack.back();
        stack.pop_back();
        if (auto fe = node.try_as<wux::FrameworkElement>();
            fe && std::wstring_view(fe.Name()) == name) {
            return fe;
        }
        int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
        for (int i = count - 1; i >= 0; i--) {
            stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
        }
    }
    return nullptr;
}

// Acrylic + a translucent overlay on top, as one acrylic brush (the calendar's
// content area is its acrylic with a lighter layer over it).
wuxm::Brush BlendBrush(wuxm::Brush const& base, wuxm::Brush const& overlay) {
    auto acrylic = base ? base.try_as<wuxm::AcrylicBrush>() : nullptr;
    auto solid = overlay ? overlay.try_as<wuxm::SolidColorBrush>() : nullptr;
    if (!acrylic || !solid) {
        return IsVisibleBrush(overlay) ? overlay : base;
    }
    auto o = solid.Color();
    double a = o.A / 255.0 * solid.Opacity();
    double t = acrylic.TintOpacity();
    double t2 = 1 - (1 - t) * (1 - a);
    auto tint = acrylic.TintColor();
    auto mix = [&](uint8_t over, uint8_t under) {
        double v = t2 > 0 ? (over * a + under * t * (1 - a)) / t2 : under;
        return (uint8_t)std::clamp(v + 0.5, 0.0, 255.0);
    };
    auto fallback = acrylic.FallbackColor();
    auto mixFallback = [&](uint8_t over, uint8_t under) {
        return (uint8_t)std::clamp(over * a + under * (1 - a) + 0.5, 0.0,
                                   255.0);
    };

    wuxm::AcrylicBrush result;
    result.BackgroundSource(acrylic.BackgroundSource());
    result.TintColor(
        {tint.A, mix(o.R, tint.R), mix(o.G, tint.G), mix(o.B, tint.B)});
    result.TintOpacity(t2);
    result.TintLuminosityOpacity(acrylic.TintLuminosityOpacity());
    result.FallbackColor({fallback.A, mixFallback(o.R, fallback.R),
                          mixFallback(o.G, fallback.G),
                          mixFallback(o.B, fallback.B)});
    return result;
}

wux::FrameworkElement FirstChildElement(wux::DependencyObject const& e) {
    if (wuxm::VisualTreeHelper::GetChildrenCount(e) == 0) {
        return nullptr;
    }
    return wuxm::VisualTreeHelper::GetChild(e, 0)
        .try_as<wux::FrameworkElement>();
}

////////////////////////////////////////////////////////////////////////////////
// The notification panel's own (acrylic) background, taken when the panel is
// made transparent and given to each card instead.
thread_local wuxm::Brush t_panelBrush{nullptr};
thread_local wuxm::Brush t_calendarBrush{nullptr};
thread_local wuxm::Brush t_outlineBrush{nullptr};
thread_local double t_outlineRadius = 8;

void MakePanelTransparent(wuxc::ListViewBase const& list);
void ApplyPanelExtras(wuxc::ListViewBase const& list);
wux::FrameworkElement FindPanel(wux::DependencyObject const& list);

////////////////////////////////////////////////////////////////////////////////
// Focus guard: when a dismissed card goes away while focus is on (or inside)
// it, focus leaves the panel and Windows closes the whole panel. For a moment
// after a dismiss, focus that would go nowhere (or to a removed element) goes
// to a button that stays (Do not disturb) instead.

thread_local winrt::event_token t_focusGuardToken{};
thread_local ULONGLONG t_focusGuardUntil = 0;
thread_local winrt::weak_ref<wuxc::Control> t_focusGuardTarget;

void InstallFocusGuard() {
    if (t_focusGuardToken) {
        return;
    }
    try {
        t_focusGuardToken = wux::Input::FocusManager::LosingFocus(
            [](wf::IInspectable const&,
               wux::Input::LosingFocusEventArgs const& e) {
                if (GetTickCount64() > t_focusGuardUntil) {
                    return;
                }
                auto next = e.NewFocusedElement();
                auto nextUi = next.try_as<wux::UIElement>();
                bool bad = !nextUi;
                if (auto fe = next.try_as<wux::FrameworkElement>()) {
                    bad = !fe.IsLoaded() || fe.ActualWidth() <= 0;
                }
                if (!bad) {
                    return;
                }
                if (auto target = t_focusGuardTarget.get();
                    target && target.IsLoaded() && target != next) {
                    if (e.TrySetNewFocusedElement(target)) {
                        return;
                    }
                }
                if (e.TryCancel()) {
                    Wh_Log(L"Focus change canceled");
                }
            });
    } catch (...) {
        Wh_Log(L"Focus guard error %08X", winrt::to_hresult());
    }
}

void RemoveFocusGuard() {
    try {
        if (t_focusGuardToken) {
            wux::Input::FocusManager::LosingFocus(t_focusGuardToken);
        }
    } catch (...) {
    }
    t_focusGuardToken = {};
}

// Arms the guard for a dismiss and moves focus to the stable button now, so
// nothing focused is inside the card that goes away.
void GuardFocusForDismiss(wux::DependencyObject const& list) {
    InstallFocusGuard();
    t_focusGuardUntil = GetTickCount64() + 1500;
    auto panel = FindPanel(list);
    if (!panel) {
        return;
    }
    wuxc::Control target{nullptr};
    for (auto name : {L"DoNotDisturbButton", L"ClearAll"}) {
        target = FindByName(panel, name, 800).try_as<wuxc::Control>();
        if (target && target.IsLoaded()) {
            break;
        }
    }
    if (!target) {
        Wh_Log(L"Focus guard: no stable button found");
        return;
    }
    t_focusGuardTarget = winrt::make_weak(target);
    target.Focus(wux::FocusState::Programmatic);
}

wux::FrameworkElement ChildByName(wux::FrameworkElement const& parent,
                                  std::wstring_view name);
thread_local double t_cardLeft = -1, t_cardRight = -1;

// Our slides (sideways or up/down) go through the element's own
// CompositeTransform, made only if it has none. Windows animates notification
// items through that same transform (its Clear all, for one); replacing it
// with a different transform made those animations fail, so Clear all never
// finished and cleared nothing.
wuxm::CompositeTransform ShiftTransform(wux::UIElement const& e) {
    if (auto ct = e.RenderTransform().try_as<wuxm::CompositeTransform>()) {
        return ct;
    }
    wuxm::CompositeTransform ct;
    e.RenderTransform(ct);
    return ct;
}

class FlatList : public std::enable_shared_from_this<FlatList> {
   public:
    explicit FlatList(wuxc::ListViewBase const& list) : m_list(list) {}

    bool IsFor(wuxc::ListViewBase const& list) {
        auto l = m_list.get();
        return l && l == list;
    }
    bool IsAlive() { return m_list.get() != nullptr; }

    // Whether a point (window DIPs) is over the shown list.
    bool Covers(wf::Point point) {
        auto list = m_list.get();
        if (!list || list.Visibility() != wux::Visibility::Visible ||
            list.ActualHeight() <= 0) {
            return false;
        }
        auto bounds = list.TransformToVisual(nullptr).TransformBounds(
            {0, 0, (float)list.ActualWidth(), (float)list.ActualHeight()});
        return point.X >= bounds.X && point.X < bounds.X + bounds.Width &&
               point.Y >= bounds.Y && point.Y < bounds.Y + bounds.Height;
    }

    void Attach() {
        auto list = m_list.get();
        if (!list) {
            return;
        }
        std::weak_ptr<FlatList> weak = weak_from_this();

        m_itemsSourceToken = list.RegisterPropertyChangedCallback(
            wuxc::ItemsControl::ItemsSourceProperty(),
            [weak](wux::DependencyObject const&,
                   wux::DependencyProperty const&) {
                try {
                    if (auto self = weak.lock()) {
                        self->OnItemsSourceChanged();
                    }
                } catch (...) {
                    Wh_Log(L"ItemsSource handler error %08X",
                           winrt::to_hresult());
                }
            });

        m_containerChangingToken = list.ContainerContentChanging(
            [weak](wuxc::ListViewBase const&,
                   wuxc::ContainerContentChangingEventArgs const&) {
                try {
                    if (auto self = weak.lock()) {
                        self->QueueScan();
                    }
                } catch (...) {
                }
            });

        // The panel's height can change while it's closed (waking from sleep,
        // a display change): the space above the cards was then left sized
        // for the old height, putting a lone card at the top with a gap
        // below. Measure again whenever the area holding the list resizes.
        if (auto area = wuxm::VisualTreeHelper::GetParent(list)
                            .try_as<wux::FrameworkElement>()) {
            m_area = winrt::make_weak(area);
            m_sizeChangedToken =
                area.SizeChanged([weak](wf::IInspectable const&,
                                        wux::SizeChangedEventArgs const&) {
                    try {
                        if (auto self = weak.lock()) {
                            self->QueueScan();  // Its height on screen changed.
                        }
                    } catch (...) {
                    }
                });
        }

        m_loadedToken = list.Loaded([weak](wf::IInspectable const&,
                                           wux::RoutedEventArgs const&) {
            try {
                if (auto self = weak.lock()) {
                    self->QueueScrollToNewest();
                    self->QueueScan();  // Panel styling, even with no cards.
                }
            } catch (...) {
            }
        });

        OnItemsSourceChanged();
    }

    void Detach() {
        auto list = m_list.get();
        try {
            StopPressMirror();
            ReleaseAnchor();
            RemoveTopFade();
        } catch (...) {
        }
        UnsubscribeSource();
        if (list) {
            list.UnregisterPropertyChangedCallback(
                wuxc::ItemsControl::ItemsSourceProperty(), m_itemsSourceToken);
            list.ContainerContentChanging(m_containerChangingToken);
            list.Loaded(m_loadedToken);
            if (auto area = m_area.get()) {
                area.SizeChanged(m_sizeChangedToken);
            }
            if (m_source && Identity(list.ItemsSource()) == Identity(m_view)) {
                // Empty the list first, so Windows' own list is put back into
                // a clean list rather than over our cards (reloading the mod
                // with the panel open crashed here).
                m_settingSource = true;
                try {
                    list.ItemsSource(nullptr);
                    list.UpdateLayout();
                } catch (...) {
                }
                list.ItemsSource(m_source);
                m_settingSource = false;
            }
        }
        if (m_revealTimer) {
            m_revealTimer.Stop();
            m_revealTimer = nullptr;
        }
        m_hidden = false;
        m_settling = false;
        if (list) {
            list.ClearValue(wux::UIElement::OpacityProperty());
        }
        if (auto view = m_widenedView.get()) {
            view.Margin(m_viewMargin);
        }
        if (list && m_transitionsCleared) {
            list.ItemContainerTransitions(m_origTransitions);
        }
        RemoveNewerPill();
        RestoreStyles();
        RestoreTexts();
        m_source = nullptr;
        m_info.clear();
        m_pinnedBitmaps.clear();
        m_pinnedRefs.clear();
    }

   private:
    void OnItemsSourceChanged() {
        if (m_settingSource) {
            return;
        }
        auto list = m_list.get();
        if (!list) {
            return;
        }
        auto value = list.ItemsSource();
        if (value && Identity(value) == Identity(m_view)) {
            return;
        }

        UnsubscribeSource();
        m_source = value ? value.try_as<wuxd::ICollectionView>() : nullptr;
        if (!m_source) {
            Wh_Log(L"ItemsSource isn't a collection view, leaving it");
            return;
        }

        std::weak_ptr<FlatList> weak = weak_from_this();
        m_sourceChangedToken = m_source.VectorChanged(
            [weak](wfc::IObservableVector<wf::IInspectable> const&,
                   wfc::IVectorChangedEventArgs const& args) {
                try {
                    if (auto self = weak.lock()) {
                        self->OnSourceChanged(args);
                    }
                } catch (...) {
                    Wh_Log(L"Source change error %08X", winrt::to_hresult());
                }
            });

        // Taking over a list that's already showing notifications crashed
        // ShellExperienceHost, so wait until the panel closes (list empty).
        if (m_source.Size() > 0) {
            m_deferAttach = true;
            Wh_Log(L"Panel is open, taking over the list when it closes");
            return;
        }
        SwapIn();
    }

    void SwapIn() {
        auto list = m_list.get();
        if (!list || !m_source) {
            return;
        }
        // Windows can keep using our list objects after the mod is unloaded
        // (reloading with the panel open crashed). Keep this copy of the mod
        // in memory for the life of the process so they stay valid.
        static bool pinned = false;
        if (!pinned) {
            HMODULE module;
            pinned = GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                           GET_MODULE_HANDLE_EX_FLAG_PIN,
                                       reinterpret_cast<LPCWSTR>(&Identity),
                                       &module);
        }
        m_deferAttach = false;

        // Widen right away from the last session's measurement, so the first
        // open already has its final layout.
        if (!m_widened) {
            int l = Wh_GetIntValue(L"insetLeft", 0);
            int r = Wh_GetIntValue(L"insetRight", 0);
            if (l > 0 && l < 4000 && r >= 0 && r < 4000) {
                auto m = list.Margin();
                m_viewMargin = m;
                m_widenedView =
                    winrt::make_weak(list.as<wux::FrameworkElement>());
                list.Margin(
                    {m.Left - l / 100.0, m.Top, m.Right - r / 100.0, m.Bottom});
                m_widened = true;
                t_cardLeft = t_cardRight = 0;  // Header row lines up at once.
                Wh_Log(L"Cards widened by %.2f/%.2f (saved)", l / 100.0,
                       r / 100.0);
            }
        }

        Resort();
        m_settingSource = true;
        list.ItemsSource(m_view);
        m_settingSource = false;
        Wh_Log(L"List attached, %u items", m_flat.Size());
        QueueScan();
        QueueScrollToNewest();
    }

    void UnsubscribeSource() {
        if (m_source && m_sourceChangedToken) {
            m_source.VectorChanged(m_sourceChangedToken);
        }
        m_sourceChangedToken = {};
    }

    void OnSourceChanged(wfc::IVectorChangedEventArgs const& args) {
        if (m_deferAttach) {
            if (m_source.Size() == 0) {
                SwapIn();
            }
            return;
        }
        if (args.CollectionChange() == wfc::CollectionChange::ItemInserted) {
            auto item = m_source.GetAt(args.Index());
            auto& info = m_info[Identity(item)];
            if (!info.item) {
                info.item = item;  // Its time comes from its time label.
            }
        }
        bool empty = m_source.Size() == 0;
        if (empty) {
            m_containerState.clear();
            if (!m_wasEmpty) {
                m_emptySince = GetTickCount64();
            }
        }
        // Refilled after being empty: the panel is opening. Not when it was
        // empty only for a moment while showing (Windows refilling its list
        // as a stack opens): hiding then made the whole list blink.
        if (m_wasEmpty && !empty &&
            (m_hidden || GetTickCount64() - m_emptySince > 250)) {
            HideUntilReady();
        }
        m_wasEmpty = empty;

        QueueResort();  // Windows adds items one by one; apply once.
        QueueScan();
        if (args.CollectionChange() == wfc::CollectionChange::ItemInserted) {
            QueueScrollToNewest();
        }
    }

    void QueueResort() {
        auto list = m_list.get();
        if (m_resortQueued || !list) {
            return;
        }
        m_resortQueued = true;
        std::weak_ptr<FlatList> weak = weak_from_this();
        list.Dispatcher().RunAsync(wuc::CoreDispatcherPriority::Low, [weak]() {
            if (auto self = weak.lock()) {
                self->m_resortQueued = false;
                try {
                    self->Resort();
                } catch (...) {
                    Wh_Log(L"Resort error %08X", winrt::to_hresult());
                }
            }
        });
    }

    std::vector<wf::IInspectable> SourceItems() {
        std::vector<wf::IInspectable> items;
        if (!m_source) {
            return items;
        }
        uint32_t size = m_source.Size();
        items.reserve(size);
        for (uint32_t i = 0; i < size; i++) {
            items.push_back(m_source.GetAt(i));
        }
        return items;
    }

    // Applies Windows' groups (reversed) to our list.
    void Resort(bool forceReset = false) {
        for (auto& item : SourceItems()) {
            auto& info = m_info[Identity(item)];
            if (!info.item) {
                info.item = item;
            }
        }

        std::vector<wf::IInspectable> desired, desiredGroups;
        BuildGrouped(desired, desiredGroups);

        // Nothing to do if the order is unchanged.
        bool same = m_flat.Size() == desired.size() &&
                    m_groups.Size() == desiredGroups.size();
        for (uint32_t i = 0; same && i < desired.size(); i++) {
            same = Identity(m_flat.GetAt(i)) == Identity(desired[i]);
        }
        for (uint32_t i = 0; same && i < desiredGroups.size(); i++) {
            same = Identity(m_groups.GetAt(i)) == Identity(desiredGroups[i]);
        }
        if (same) {
            return;  // (Also when opening: nothing moved, nothing to rebuild.)
        }
        auto reset = [&]() {
            m_viewImpl->m_forward = false;
            m_flat.ReplaceAll(desired);
            m_viewImpl->m_forward = true;
            m_groups.ReplaceAll(desiredGroups);
            m_viewImpl->RaiseReset();
        };
        // Cards only going away (dismissed, not a stack closing): the rest
        // glide to their new places instead of jumping there.
        bool glide = false;
        std::unordered_map<void*, double> topsBefore;
        if (!forceReset && !m_hidden && !m_settling && m_flat.Size() > 0 &&
            !m_dismissing) {
            std::unordered_set<void*> have;
            for (auto const& item : m_flat) {
                have.insert(Identity(item));
            }
            bool added = false;
            for (auto& item : desired) {
                if (!have.erase(Identity(item))) {
                    added = true;
                    break;
                }
            }
            glide = !added && !have.empty();
            if (glide) {
                topsBefore = ScreenTops();
            }
        }

        // Panel showing: a stack opening or closing slides.
        bool closing = false;
        if (!forceReset && !m_hidden && !m_settling && m_flat.Size() > 0 &&
            !g_settings.carousel) {  // (Flipping: stacks open and close still.)
            std::unordered_set<void*> want, have;
            for (auto& item : desired) {
                want.insert(Identity(item));
            }
            std::vector<wf::IInspectable> removed;
            for (auto const& item : m_flat) {
                have.insert(Identity(item));
                if (!want.contains(Identity(item))) {
                    removed.push_back(item);
                }
            }
            for (auto& item : desired) {
                if (!have.contains(Identity(item))) {
                    m_slideIn.insert(Identity(item));
                }
            }
            closing = !removed.empty();
        }

        // The card that stays put: the newest of the stack that opens or
        // closes (the cards come and go above it, newest at bottom).
        wf::IInspectable anchor{nullptr};
        double before = NAN;
        uint32_t oldGroups = m_groups.Size(), oldCards = m_flat.Size();
        if (!forceReset && !m_hidden && !m_settling && m_flat.Size() > 0) {
            anchor = AnchorFor(desired, desiredGroups, before);
            // An arrow changed a stack's card: that card stays where it was.
            if (m_flipGroup && !std::isnan(m_flipTop)) {
                for (auto& [item, info] : m_carouselOf) {
                    if (info.group == m_flipGroup) {
                        for (auto& d : desired) {
                            if (Identity(d) == item) {
                                anchor = d;
                                before = m_flipTop;
                            }
                        }
                    }
                }
                m_flipTop = NAN;
            }
        }
        bool incremental = false;
        if (!forceReset && m_flat.Size() > 0) {
            try {
                incremental = GroupedIncremental(desired, desiredGroups);
            } catch (...) {
                Wh_Log(L"Grouped update failed (%08X), rebuilding",
                       winrt::to_hresult());
                incremental = false;
            }
        }
        bool anchored = anchor && !std::isnan(before);
        m_containerState.clear();  // Cards change: style them all again.
        QueueScan();
        if (!incremental) {
            double fromBottom = DistanceFromBottom();
            reset();
            if (!anchored) {
                KeepDistanceFromBottom(fromBottom);
            }
            if (forceReset) {
                m_containerState.clear();  // Style and read labels again.
                Wh_Log(L"Cards rebuilt");
            }
        }
        if (anchored) {
            LockAnchor(anchor, before);
            if (closing && !g_settings.carousel) {
                // Applied at once (cards below the view aren't built, so
                // nothing can slide in from there): the newest card takes
                // the stack's top. If the list got too short to scroll that
                // far, it lands lower: start the whole list where the top
                // was and let it glide there, the newest card fading in.
                double now = CardTop(anchor);
                auto list = m_list.get();
                auto panel = list ? list.ItemsPanelRoot() : nullptr;
                if (panel && !std::isnan(now) && std::abs(before - now) > 0.5) {
                    Slide(panel, (float)(before - now), 0, 1, 1, 300);
                }
                if (auto c = list ? list.ContainerFromItem(anchor)
                                        .try_as<wux::UIElement>()
                                  : nullptr) {
                    Slide(c, 0, 0, 0.3f, 1, 300);
                }
            }
            Wh_Log(L"Stack change: %u->%u groups, %u->%u cards, %s", oldGroups,
                   (uint32_t)desiredGroups.size(), oldCards,
                   (uint32_t)desired.size(),
                   incremental ? L"in place" : L"rebuilt");
        } else if (glide && !topsBefore.empty()) {
            try {
                GlideMoved(topsBefore);
            } catch (...) {
                Wh_Log(L"Glide error %08X", winrt::to_hresult());
            }
        }
        if (!incremental && GetTickCount64() >= m_holdScrollUntil) {
            QueueScrollToNewest();
        }
    }

    // The card that stays put when a stack opens or closes: the stack's
    // first (newest) card, under its header. Its other cards come and go
    // below it.
    wf::IInspectable AnchorFor(
        std::vector<wf::IInspectable> const& desired,
        std::vector<wf::IInspectable> const& desiredGroups,
        double& top) {
        top = NAN;
        std::unordered_set<void*> want, have;
        for (auto& item : desired) {
            want.insert(Identity(item));
        }
        for (auto const& item : m_flat) {
            have.insert(Identity(item));
        }
        // A group's first card, if it stays and the group's other cards
        // change (some of them aren't in `members`).
        auto firstIfChanging =
            [&](wf::IInspectable const& group,
                std::unordered_set<void*> const& members) -> wf::IInspectable {
            auto items = group.as<wuxd::ICollectionViewGroup>().GroupItems();
            if (!items.Size()) {
                return nullptr;
            }
            auto first = items.GetAt(0);
            if (!want.contains(Identity(first)) ||
                !have.contains(Identity(first))) {
                return nullptr;  // Its first card itself comes or goes.
            }
            for (auto const& item : items) {
                if (!members.contains(Identity(item))) {
                    return first;
                }
            }
            return nullptr;
        };
        // Closing: a group of ours losing cards. Opening: a new group gaining.
        wf::IInspectable anchor{nullptr};
        for (auto const& group : m_groups) {
            if ((anchor = firstIfChanging(group, want))) {
                break;
            }
        }
        for (size_t g = 0; !anchor && g < desiredGroups.size(); g++) {
            anchor = firstIfChanging(desiredGroups[g], have);
        }
        if (anchor) {
            top = CardTop(anchor);
        }
        return anchor;
    }

   public:
    // The bar under the list moved (the calendar below it collapsed or
    // expanded): the space above the cards is measured to the bar, so
    // measure again, or the cards stay where the bar used to be.
    void BarMoved() { QueueScan(); }

    // A press on a card (its "+N"/"See fewer" button, or the card itself):
    // hold it where it is right away, before Windows scrolls or changes
    // anything (Windows scrolls a stack's top into view on "See fewer").
    void OnCardPressed(wux::FrameworkElement const& container) {
        auto list = m_list.get();
        if (!list || m_hidden || m_settling) {
            return;
        }
        auto item = list.ItemFromContainer(container);
        double top = item ? CardTop(item) : NAN;
        if (item && !std::isnan(top)) {
            LockAnchor(item, top);
        }
    }

   private:
    // A card's top, in the list's scroll viewer (NAN if it has no card).
    double CardTop(wf::IInspectable const& item) {
        auto list = m_list.get();
        auto sv = ListScrollViewer();
        if (!list || !sv) {
            return NAN;
        }
        auto c = list.ContainerFromItem(item).try_as<wux::UIElement>();
        if (!c) {
            return NAN;
        }
        return c.TransformToVisual(sv).TransformPoint({0, 0}).Y;
    }

    // Holds a card at the same place in the view for a moment: now (before
    // anything is drawn) and on every frame after, while Windows lays out
    // and measures the cards around it. Scrolling by hand lets go.
    void LockAnchor(wf::IInspectable const& item, double top) {
        auto list = m_list.get();
        if (!list) {
            return;
        }
        m_anchorItem = item;
        m_anchorTop = top;
        m_wasAtBottom = false;  // A card is held: not pinned to the bottom.
        m_anchorUntil = GetTickCount64() + 1200;
        HoldScroll();
        if (!m_anchorWheelHooked) {
            m_anchorWheelHooked = true;
            std::weak_ptr<FlatList> weak = weak_from_this();
            list.AddHandler(wux::UIElement::PointerWheelChangedEvent(),
                            winrt::box_value(wuxi::PointerEventHandler(
                                [weak](wf::IInspectable const&,
                                       wuxi::PointerRoutedEventArgs const&) {
                                    if (auto self = weak.lock()) {
                                        self->ReleaseAnchor();
                                    }
                                })),
                            true);
        }
        ApplyAnchor();
        if (!m_anchorFrameToken) {
            std::weak_ptr<FlatList> weak = weak_from_this();
            m_anchorFrameToken = wuxm::CompositionTarget::Rendering(
                [weak](wf::IInspectable const&, wf::IInspectable const&) {
                    auto self = weak.lock();
                    if (!self) {
                        return;
                    }
                    try {
                        if (GetTickCount64() >= self->m_anchorUntil) {
                            self->ReleaseAnchor();
                        } else {
                            self->ApplyAnchor();
                        }
                    } catch (...) {
                        self->ReleaseAnchor();
                    }
                });
        }
    }

    void ReleaseAnchor() {
        if (m_anchorFrameToken) {
            wuxm::CompositionTarget::Rendering(m_anchorFrameToken);
            m_anchorFrameToken = {};
        }
        m_anchorItem = nullptr;
        m_anchorUntil = 0;
    }

    void ApplyAnchor() {
        auto list = m_list.get();
        auto sv = ListScrollViewer();
        if (!list || !sv || !m_anchorItem) {
            return;
        }
        list.UpdateLayout();
        double now = CardTop(m_anchorItem);
        if (std::isnan(now)) {
            uint32_t index;
            if (!m_flat.IndexOf(m_anchorItem, index)) {
                return;  // Gone (opened or dismissed); a new anchor follows.
            }
            // Rebuilt and not made yet: bring it in, then correct.
            list.ScrollIntoView(m_anchorItem);
            list.UpdateLayout();
            now = CardTop(m_anchorItem);
            if (std::isnan(now)) {
                return;
            }
        }
        if (std::abs(now - m_anchorTop) < 0.5) {
            return;
        }
        double y = std::clamp(sv.VerticalOffset() + (now - m_anchorTop), 0.0,
                              sv.ScrollableHeight());
        sv.ChangeView(nullptr, y, nullptr, true);
        list.UpdateLayout();
    }

    // Windows' own app groups, newest group at the bottom; inside a group
    // Windows' own order: its newest card first, under the header, with
    // the rest of its stack opening below it.
    void BuildGrouped(std::vector<wf::IInspectable>& desired,
                      std::vector<wf::IInspectable>& desiredGroups) {
        desired.clear();
        desiredGroups.clear();
        std::unordered_map<void*, wf::IInspectable> keep;
        m_firstInGroup.clear();
        m_expandedParent.clear();
        m_expandedLast.clear();
        m_candidateLast.clear();
        m_groupOfItem.clear();
        m_carouselOf.clear();
        m_leftOut = 0;
        std::unordered_set<void*> open;
        std::unordered_map<void*, std::pair<void*, size_t>> shape;
        std::unordered_set<void*> present;  // Left-out rows still there.
        auto sourceGroups = m_source.CollectionGroups();
        if (!sourceGroups) {
            return;
        }
        uint32_t count = sourceGroups.Size();
        for (uint32_t n = 0; n < count; n++) {
            uint32_t g = count - 1 - n;  // Newest at bottom.
            auto cvg =
                sourceGroups.GetAt(g).try_as<wuxd::ICollectionViewGroup>();
            if (!cvg) {
                continue;
            }
            auto appGroup = cvg.Group();
            std::vector<wf::IInspectable> items;
            auto src = cvg.GroupItems();
            uint32_t size = src.Size();
            for (uint32_t k = 0; k < size; k++) {
                auto item = src.GetAt(k);
                if (m_subgroupRows.contains(Identity(item))) {
                    // A sub-group's title row repeats the app's header: left
                    // out, so its notification joins the header like any
                    // other app's.
                    present.insert(Identity(item));
                    continue;
                }
                items.push_back(item);  // Newest first, under its header.
            }
            if (items.empty()) {
                continue;
            }
            void* id = Identity(appGroup);
            void* first = Identity(items[0]);
            shape[id] = {first, items.size()};
            for (auto const& item : items) {
                m_groupOfItem[Identity(item)] = id;
            }
            // Several cards aren't always an open stack: Windows also shows
            // a few cards of an app without one. A stack is open when it was
            // seen open, or its one card just got the rest below it (the
            // "+N" press); else when its last card shows Windows' "See fewer".
            bool isOpen = false;
            if (items.size() > 1) {
                auto prev = m_groupShape.find(id);
                isOpen =
                    m_stackOpen.contains(id) ||
                    (prev != m_groupShape.end() && prev->second.second == 1 &&
                     prev->second.first == first);
                m_candidateLast[Identity(items.back())] = {id, first,
                                                           items.back()};
            }
            // An open stack shows one card at a time, in its place under the
            // header; arrows on it go through the rest.
            if (!isOpen) {
                m_autoOpened.erase(id);  // Closed (again): opened again.
            }
            std::vector<wf::IInspectable> shown = items;
            if (isOpen && !g_settings.carousel) {
                open.insert(id);
                m_expandedParent[first] = items.back();
                m_expandedLast.insert(Identity(items.back()));
            } else if (isOpen) {
                open.insert(id);
                // A card being dismissed stays (hidden, flat) until Windows
                // takes it away; its neighbour shows in its place already.
                size_t gone = items.size();
                if (m_dismissing) {
                    for (size_t k = 0; k < items.size(); k++) {
                        if (Identity(items[k]) == Identity(m_dismissing)) {
                            gone = k;
                        }
                    }
                }
                if (gone < items.size() && items.size() > 1) {
                    size_t next = gone + 1 < items.size() ? gone + 1 : gone - 1;
                    size_t after =
                        next > gone ? next - 1 : next;  // Once it's gone.
                    m_carousel[id] = after;
                    shown = {items[next], items[gone]};
                    void* showing = Identity(items[next]);
                    m_expandedParent[showing] = items.back();
                    m_expandedLast.insert(Identity(items.back()));
                    m_carouselOf[showing] = {id, after, items.size() - 1};
                    m_leftOut += (uint32_t)(items.size() - 2);
                } else {
                    size_t idx = std::min(m_carousel[id], items.size() - 1);
                    m_carousel[id] = idx;
                    shown = {items[idx]};
                    void* showing = Identity(items[idx]);
                    m_expandedParent[showing] = items.back();
                    m_expandedLast.insert(Identity(items.back()));
                    m_carouselOf[showing] = {id, idx, items.size()};
                    m_leftOut += (uint32_t)(items.size() - 1);
                }
            }
            m_firstInGroup.insert(Identity(shown[0]));
            // Reuse the group object only if its items are unchanged: a
            // group the list shows must not change outside a reset.
            wf::IInspectable group{nullptr};
            if (auto found = m_groupedOf.find(id); found != m_groupedOf.end()) {
                auto old = found->second.as<wuxd::ICollectionViewGroup>();
                auto oldItems = old.GroupItems();
                bool same = oldItems.Size() == shown.size();
                for (uint32_t k = 0; same && k < shown.size(); k++) {
                    same = Identity(oldItems.GetAt(k)) == Identity(shown[k]);
                }
                if (same) {
                    group = found->second;
                }
            }
            if (!group) {
                auto made = winrt::make_self<OneItemGroup>(appGroup, shown[0]);
                for (size_t k = 1; k < shown.size(); k++) {
                    made->m_items.Append(shown[k]);
                }
                group = made.as<wf::IInspectable>();
            }
            keep[id] = group;
            desiredGroups.push_back(group);
            desired.insert(desired.end(), shown.begin(), shown.end());
        }
        m_groupedOf = std::move(keep);
        m_stackOpen = std::move(open);
        m_groupShape = std::move(shape);
        // Forget cards that are gone (their addresses get reused).
        m_leftOut += (uint32_t)present.size();
        std::erase_if(m_carousel, [&](auto const& kv) {
            return !m_stackOpen.contains(kv.first);
        });
        if (m_dismissing && !m_groupOfItem.contains(Identity(m_dismissing))) {
            // Gone: its (reused) list item gets its look back.
            if (auto c = m_dismissingItem.get()) {
                c.ClearValue(wux::UIElement::OpacityProperty());
                c.ClearValue(wux::FrameworkElement::MaxHeightProperty());
            }
            m_dismissing = nullptr;
            m_dismissingItem = nullptr;
        }
        auto gone = [&](void* i) {
            return !m_groupOfItem.contains(i) && !present.contains(i);
        };
        std::erase_if(m_classified, gone);
        std::erase_if(m_subgroupRows, gone);
    }

    bool IsFirstInGroup(void* item) { return m_firstInGroup.contains(item); }

    // Finds a sub-group's title row (e.g. "Windows Security" under the
    // Windows Security header) once its text is in: only a notification has
    // a time. The next build leaves it out.
    void ClassifyCard(wux::FrameworkElement const& container, void* id) {
        if (m_classified.contains(id)) {
            return;
        }
        auto view = FindByName(container, L"NotificationContentView", 150);
        if (!view || view.ActualHeight() <= 0) {
            return;
        }
        bool hasText = false;
        for (auto name :
             {L"Title", L"Content", L"SenderName", L"Attribution"}) {
            if (auto tb = FindByName(view, name, 150).try_as<wuxc::TextBlock>();
                tb && !tb.Text().empty()) {
                hasText = true;
                break;
            }
        }
        if (!hasText) {
            return;  // Not filled in yet.
        }
        m_classified.insert(id);
        if (ReadTimeLabel(view).ticks) {
            return;
        }
        m_subgroupRows.insert(id);
        Wh_Log(L"Sub-group row found, left out");
        QueueResort();
    }

    // A later card of an open stack (indented under its first card).
    bool IsNested(void* item) {
        auto g = m_groupOfItem.find(item);
        return g != m_groupOfItem.end() && m_stackOpen.contains(g->second) &&
               !m_firstInGroup.contains(item);
    }

    enum : int {
        kMargin = 1,
        kShape = 2,
        kBrushes = 4,
        kClip = 16,
        kImage = 32,
        kCache = 64,
        kAlign = 128,
        kPad = 256,
        kLogo = 512,
        kPresenter = 1024,
        kIndent = 2048,
        kTransform = 4096,
        kHidden = 8192
    };

    // Screenshot previews are laid out to reach past the card's edges. Undo
    // that and scale them to fit inside the card, with rounded corners.
    // Re-checks the card once a preview finishes loading.
    void WatchImage(wuxc::Image const& image,
                    wux::FrameworkElement const& container) {
        void* id = Identity(image);
        if (m_watchedImages.contains(id)) {
            return;
        }
        m_watchedImages.insert(id);
        std::weak_ptr<FlatList> weak = weak_from_this();
        void* cid = Identity(container);
        image.ImageOpened(
            [weak, cid](wf::IInspectable const&, wux::RoutedEventArgs const&) {
                try {
                    if (auto self = weak.lock()) {
                        if (auto it = self->m_containerState.find(cid);
                            it != self->m_containerState.end()) {
                            it->second.finished = false;
                            it->second.passes = 0;
                        }
                        self->QueueScan();
                    }
                } catch (...) {
                }
            });
    }

    // Icons are shared pictures, and XAML decodes each one to whatever size
    // it is drawn at. While opening, the same picture is drawn in a stacked
    // card (small), our cards (48 px) and cards being rebuilt, so it was
    // decoded at several sizes at once and came out broken: a magnified
    // corner, a tiny dot or blank. Pin each small picture to one decode
    // size, so its size never changes after that. (XAML keeps the picture's
    // data, so this decodes again from memory, not from the used-up stream.)
    void PinIconDecodeSizes(wux::DependencyObject const& container) {
        std::vector<wux::DependencyObject> stack{container};
        int budget = 400;
        while (!stack.empty() && budget-- > 0) {
            auto node = stack.back();
            stack.pop_back();
            auto image = node.try_as<wuxc::Image>();
            if (!image) {
                int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
                for (int i = count - 1; i >= 0; i--) {
                    stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
                }
                continue;
            }
            auto bitmap = image.Source().try_as<wuxm::Imaging::BitmapImage>();
            if (!bitmap || m_pinnedBitmaps.contains(Identity(bitmap))) {
                continue;
            }
            double shown = std::max(image.ActualWidth(), image.ActualHeight());
            if (shown <= 0 || shown >= 120) {
                continue;  // Not laid out yet, or a preview.
            }
            try {
                if (bitmap.DecodePixelWidth() == 0 &&
                    bitmap.DecodePixelHeight() == 0) {
                    int size = (int)std::ceil(std::max(shown, 48.0));
                    bitmap.DecodePixelType(
                        wuxm::Imaging::DecodePixelType::Logical);
                    bitmap.DecodePixelWidth(size);  // Keeps its shape.
                }
            } catch (...) {
            }
            m_pinnedBitmaps.insert(Identity(bitmap));
            m_pinnedRefs.push_back(bitmap);
        }
    }

    bool FitImages(wux::FrameworkElement const& container,
                   wux::FrameworkElement const& card) {
        bool changed = false;
        std::vector<wux::DependencyObject> stack{container};
        int budget = 400;
        while (!stack.empty() && budget-- > 0) {
            auto node = stack.back();
            stack.pop_back();
            auto image = node.try_as<wuxc::Image>();
            if (!image) {
                int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
                for (int i = count - 1; i >= 0; i--) {
                    stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
                }
                continue;
            }
            // Only large images (previews), not app logos. A preview that
            // hasn't loaded yet keeps the card open until it has.
            auto source = image.Source().try_as<wuxm::Imaging::BitmapSource>();
            bool isLogo = (image.Width() > 0 && image.Width() <= 64) ||
                          (image.Height() > 0 && image.Height() <= 64);
            if (isLogo) {
                // Logos are drawn unscaled at whatever size the picture was
                // decoded at. When a card got another notification's decode
                // size, a logo showed as a magnified corner (black square
                // with a sliver of green) or a tiny dot. Scale it to its box
                // instead, so the decode size no longer matters.
                if (image.Stretch() != wuxm::Stretch::Uniform &&
                    image.Stretch() != wuxm::Stretch::UniformToFill) {
                    image.Stretch(wuxm::Stretch::Uniform);
                    Remember(image, kLogo);
                    changed = true;
                }
                continue;
            }
            // Judge by the size shown, not the file: app icons are often
            // large files shown small, and must be left alone.
            bool large = image.ActualWidth() >= 120;
            if (!large) {
                if (!m_fittedImages.contains(Identity(image)) &&
                    image.ActualWidth() == 0) {
                    WatchImage(image, container);  // Not laid out yet.
                    m_imagePending = true;
                }
                continue;
            }

            // Undo the sideways bleed of the preview (negative left/right
            // margins) on the image and its closest parents only; touching
            // anything higher changed the whole card's layout.
            wux::DependencyObject up = image;
            for (int i = 0; i < 3 && up && up != card && up != container; i++) {
                if (auto fe = up.try_as<wux::FrameworkElement>()) {
                    auto m = fe.Margin();
                    if (m.Left < 0 || m.Right < 0) {
                        fe.Margin({std::max(m.Left, 0.0), m.Top,
                                   std::max(m.Right, 0.0), m.Bottom});
                        Remember(fe, kMargin);
                        changed = true;
                    }
                }
                up = wuxm::VisualTreeHelper::GetParent(up);
            }

            // Fill the card's width as a fixed-height preview (cropped
            // to fit), like a thumbnail inside the bubble.
            // Checked by value, not "done once": a stack opening or closing
            // re-templates its cards and puts Windows' own preview look back.
            if (image.Stretch() != wuxm::Stretch::UniformToFill ||
                image.Height() != 160 || image.Margin().Left != 12) {
                m_fittedImages.insert(Identity(image));
                image.Stretch(wuxm::Stretch::UniformToFill);
                image.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
                image.VerticalAlignment(wux::VerticalAlignment::Top);
                image.Height(160);
                image.Margin({12, 4, 12, 14});
                Remember(image, kImage);
                changed = true;
            }
        }
        return changed;
    }

    void Remember(wux::FrameworkElement const& e, int flags) {
        auto& entry = m_styled[Identity(e)];
        if (!entry.first.get()) {
            entry.first = winrt::make_weak(e);
        }
        entry.second |= flags;
    }

    void RestoreStyles() {
        for (auto& [id, entry] : m_styled) {
            if (auto e = entry.first.get()) {
                if (entry.second & kMargin) {
                    e.ClearValue(wux::FrameworkElement::MarginProperty());
                }
                if (entry.second & (kShape | kBrushes)) {
                    ClearLook(e, entry.second & kBrushes);
                }
                if (entry.second & kClip) {
                    e.ClearValue(wux::UIElement::ClipProperty());
                }
                if (entry.second & kPad) {
                    e.ClearValue(wuxc::Control::PaddingProperty());
                }
                if (entry.second & kAlign) {
                    e.ClearValue(
                        wux::FrameworkElement::VerticalAlignmentProperty());
                    e.ClearValue(wuxc::ScrollViewer::
                                     VerticalScrollBarVisibilityProperty());
                }
                if (entry.second & kCache) {
                    e.ClearValue(wuxc::ItemsStackPanel::CacheLengthProperty());
                    // Not a dependency property: put back Windows' default.
                    if (auto stack = e.try_as<wuxc::ItemsStackPanel>()) {
                        stack.ItemsUpdatingScrollMode(
                            wuxc::ItemsUpdatingScrollMode::KeepItemsInView);
                    }
                }
                if (entry.second & kLogo) {
                    e.ClearValue(wuxc::Image::StretchProperty());
                }
                if (entry.second & kHidden) {
                    e.ClearValue(wux::UIElement::OpacityProperty());
                    e.ClearValue(wux::UIElement::IsHitTestVisibleProperty());
                }
                if (entry.second & kTransform) {
                    e.ClearValue(wux::UIElement::RenderTransformProperty());
                }
                if (entry.second & kIndent) {
                    if (auto saved = m_indented.find(id);
                        saved != m_indented.end()) {
                        e.Margin(saved->second.margin);
                        e.Width(saved->second.width);
                        e.HorizontalAlignment(saved->second.align);
                    }
                }
                if (entry.second & kPresenter) {
                    using P = wuxc::Primitives::ListViewItemPresenter;
                    for (auto dp : {P::PointerOverBackgroundProperty(),
                                    P::PressedBackgroundProperty(),
                                    P::SelectedBackgroundProperty(),
                                    P::SelectedPointerOverBackgroundProperty(),
                                    P::SelectedPressedBackgroundProperty()}) {
                        e.ClearValue(dp);
                    }
                }
                if (entry.second & kImage) {
                    e.ClearValue(wuxc::Image::StretchProperty());
                    e.ClearValue(wux::FrameworkElement::MarginProperty());
                    e.ClearValue(wux::FrameworkElement::HeightProperty());
                    e.ClearValue(wux::FrameworkElement::WidthProperty());
                    e.ClearValue(
                        wux::FrameworkElement::HorizontalAlignmentProperty());
                    e.ClearValue(
                        wux::FrameworkElement::VerticalAlignmentProperty());
                }
            }
        }
        m_styled.clear();
        m_indented.clear();
        for (auto& weak : m_hiddenSeeMoreRefs) {
            if (auto v = weak.get()) {
                v.ClearValue(wux::FrameworkElement::MaxHeightProperty());
                v.ClearValue(wux::UIElement::ClipProperty());
            }
        }
        m_hiddenSeeMoreRefs.clear();
        m_hiddenSeeMore.clear();
    }

    // Header + notification become one rounded card with a gap below.
    // X of `element` inside `ancestor` from layout alone, ignoring render
    // transforms and Translation (a card mid-swipe or mid-animation reported
    // a shifted X, which pushed its header and clip sideways).
    static bool LayoutX(wux::FrameworkElement const& element,
                        wux::DependencyObject const& ancestor,
                        double& x) {
        x = 0;
        wux::DependencyObject node = element;
        for (int i = 0; i < 40 && node && node != ancestor; i++) {
            auto fe = node.try_as<wux::FrameworkElement>();
            if (!fe) {
                return false;
            }
            auto slot = wuxc::Primitives::LayoutInformation::GetLayoutSlot(fe);
            auto m = fe.Margin();
            double free = slot.Width - m.Left - m.Right - fe.ActualWidth();
            double offset = m.Left;
            switch (fe.HorizontalAlignment()) {
                case wux::HorizontalAlignment::Right:
                    offset += std::max(0.0, free);
                    break;
                case wux::HorizontalAlignment::Center:
                case wux::HorizontalAlignment::Stretch:
                    offset += std::max(0.0, free) / 2;
                    break;
                default:
                    break;
            }
            x += slot.X + offset;
            node = wuxm::VisualTreeHelper::GetParent(node);
        }
        return node == ancestor;
    }

   public:
   private:
    // Pressing a card: Windows shrinks the card (Grid#MainGrid's transform).
    // Its app header is a separate element, so every frame while that runs
    // the header gets the same scale, about the same point: one piece.
    // Dragging a card sideways (Windows' drag to dismiss) moves its list
    // item (the item's own CompositeTransform, as Windows moves a header
    // and its group when the header is dragged). The header joined to the
    // card gets the same offset, so the two slide as one.
    struct PressMirror {
        winrt::weak_ref<wux::FrameworkElement> source;  // Grid#MainGrid.
        winrt::weak_ref<wux::FrameworkElement> header;
        winrt::weak_ref<wux::FrameworkElement> container;
        bool pressed = false;
        uint64_t idleSince = 0;
        bool moved = false;
    };

    static wuxm::CompositeTransform ItemTransform(wux::UIElement const& e) {
        auto t = e.RenderTransform().try_as<wuxm::CompositeTransform>();
        if (!t) {
            t = wuxm::CompositeTransform();
            e.RenderTransform(t);
        }
        return t;
    }
    PressMirror m_press;
    winrt::event_token m_pressFrameToken{};

    void StopPressMirror() {
        if (m_pressFrameToken) {
            wuxm::CompositionTarget::Rendering(m_pressFrameToken);
            m_pressFrameToken = {};
        }
        if (auto h = m_press.header.get()) {
            try {
                auto v =
                    wux::Hosting::ElementCompositionPreview::GetElementVisual(
                        h);
                v.Scale({1, 1, 1});
                if (m_press.moved) {
                    ItemTransform(h).TranslateX(0);
                }
            } catch (...) {
            }
        }
        m_press = {};
    }

    void PressFrame() {
        auto src = m_press.source.get();
        auto container = m_press.container.get();
        auto header = m_press.header.get();
        if (!src || !container) {
            StopPressMirror();
            return;
        }
        auto ct = src.RenderTransform().try_as<wuxm::CompositeTransform>();
        double sx = ct ? ct.ScaleX() : 1, sy = ct ? ct.ScaleY() : 1;
        auto item =
            container.RenderTransform().try_as<wuxm::CompositeTransform>();
        double tx = item ? item.TranslateX() : 0;
        bool idle = std::abs(sx - 1) < 0.0005 && std::abs(sy - 1) < 0.0005 &&
                    std::abs(tx) < 0.5;
        uint64_t now = GetTickCount64();
        if (idle && !m_press.pressed) {
            if (!m_press.idleSince) {
                m_press.idleSince = now;
            } else if (now - m_press.idleSince > 600) {
                StopPressMirror();  // Done (or never started).
                return;
            }
        } else {
            m_press.idleSince = 0;
        }
        if (!header) {
            return;
        }
        // Moved like Windows moves it (its item's transform).
        auto ht = ItemTransform(header);
        if (ht.TranslateX() != tx) {
            ht.TranslateX(tx);
            m_press.moved = true;
        }
        // Scaled on the composition layer (like Windows' own flyout
        // animations): a XAML transform made the header's acrylic draw see-
        // through while scaled. About the card's fixed point.
        auto origin = src.RenderTransformOrigin();
        wf::Point p{
            (float)(origin.X * src.ActualWidth() + (ct ? ct.CenterX() : 0)),
            (float)(origin.Y * src.ActualHeight() + (ct ? ct.CenterY() : 0))};
        auto c = src.TransformToVisual(header).TransformPoint(p);
        auto v =
            wux::Hosting::ElementCompositionPreview::GetElementVisual(header);
        v.CenterPoint({c.X, c.Y, 0});
        v.Scale({(float)sx, (float)sy, 1});
    }

    void StartPressMirror(wux::FrameworkElement const& container) {
        auto list = m_list.get();
        if (!list) {
            return;
        }
        // The header goes along only with the card joined to it (a
        // group's first).
        wux::FrameworkElement header{nullptr};
        if (IsFirstInGroup(Identity(list.ItemFromContainer(container)))) {
            header = list.GroupHeaderContainerFromItemContainer(container)
                         .try_as<wux::FrameworkElement>();
        }
        auto src = FindByName(container, L"MainGrid", 60);
        if (!src) {
            return;
        }
        if (m_press.container.get() != container) {
            StopPressMirror();
            m_press.container = winrt::make_weak(container);
        }
        m_press.header = header ? winrt::make_weak(header)
                                : winrt::weak_ref<wux::FrameworkElement>{};
        m_press.source = winrt::make_weak(src);
        m_press.pressed = true;
        m_press.idleSince = 0;
        if (!m_pressFrameToken) {
            std::weak_ptr<FlatList> weak = weak_from_this();
            m_pressFrameToken = wuxm::CompositionTarget::Rendering(
                [weak](wf::IInspectable const&, wf::IInspectable const&) {
                    if (auto self = weak.lock()) {
                        try {
                            self->PressFrame();
                        } catch (...) {
                            self->StopPressMirror();
                        }
                    }
                });
        }
    }

    void HookPress(wux::FrameworkElement const& container) {
        void* id = Identity(container);
        if (m_pressHooked.contains(id)) {
            return;
        }
        m_pressHooked.insert(id);
        std::weak_ptr<FlatList> weak = weak_from_this();
        container.AddHandler(wux::UIElement::PointerPressedEvent(),
                             winrt::box_value(wuxi::PointerEventHandler(
                                 [weak](wf::IInspectable const& sender,
                                        wuxi::PointerRoutedEventArgs const&) {
                                     auto self = weak.lock();
                                     auto fe =
                                         sender.try_as<wux::FrameworkElement>();
                                     if (self && fe) {
                                         try {
                                             self->OnCardPressed(fe);
                                             self->StartPressMirror(fe);
                                         } catch (...) {
                                         }
                                     }
                                 })),
                             true);
        auto up = wuxi::PointerEventHandler(
            [weak](wf::IInspectable const&,
                   wuxi::PointerRoutedEventArgs const&) {
                if (auto self = weak.lock()) {
                    self->m_press.pressed = false;  // Mirror until it settles.
                }
            });
        for (auto ev : {wux::UIElement::PointerReleasedEvent(),
                        wux::UIElement::PointerCaptureLostEvent(),
                        wux::UIElement::PointerCanceledEvent(),
                        wux::UIElement::PointerExitedEvent()}) {
            container.AddHandler(ev, winrt::box_value(up), true);
        }
    }

    static constexpr double kNestIndent = 14;

    // "See fewer" on an open stack's first card (under the header, where the
    // stack was opened) instead of under its last card. Windows' own button
    // stays where Windows put it, only hidden, and ours presses it.
    // The card's ItemGrid (container > presenter > FlexibleItemView >
    // MainGrid > ItemGrid), and Windows' SeeMoreLessView in it. Windows only
    // creates that view in cards that need a "+N" or "See fewer" button: an
    // open stack's first card has none.
    static wuxc::Grid ItemGridOf(wux::DependencyObject const& container) {
        auto view = FindByClass(container, L"ActionCenter.FlexibleItemView", 8);
        return view ? FindByName(view, L"ItemGrid", 30).try_as<wuxc::Grid>()
                    : nullptr;
    }

    static wux::FrameworkElement SeeMoreLessIn(wuxc::Grid const& itemGrid) {
        if (!itemGrid) {
            return nullptr;
        }
        for (auto child : itemGrid.Children()) {
            if (std::wstring_view(winrt::get_class_name(child)) ==
                L"ActionCenter.SeeMoreLessView") {
                return child.try_as<wux::FrameworkElement>();
            }
        }
        return nullptr;
    }

    static wux::FrameworkElement SeeMoreLessOf(
        wux::DependencyObject const& container) {
        return SeeMoreLessIn(ItemGridOf(container));
    }

    static wuxc::Button ButtonIn(wux::FrameworkElement const& view) {
        return view ? FindByClass(view, L"Windows.UI.Xaml.Controls.Button", 10)
                          .try_as<wuxc::Button>()
                    : nullptr;
    }

    static winrt::hstring ButtonText(wuxc::Button const& button) {
        auto text =
            winrt::unbox_value_or<winrt::hstring>(button.Content(), L"");
        if (text.empty()) {
            if (auto tb = FindByClass(button,
                                      L"Windows.UI.Xaml.Controls.TextBlock", 12)
                              .try_as<wuxc::TextBlock>()) {
                text = tb.Text();
            }
        }
        return text;
    }

    void UpdateSeeFewer(wux::FrameworkElement const& container, void* id) {
        auto grid = ItemGridOf(container);
        if (!grid) {
            return;
        }
        auto view = SeeMoreLessIn(grid);  // Null in most cards.
        // Windows creates a card's "See fewer" area a moment after the stack
        // opens, without any event the list reports: the card's grid grows
        // when it does, so that's watched and the card handled again then.
        auto candidate = m_candidateLast.find(id);
        if (view && candidate != m_candidateLast.end() &&
            !m_expandedLast.contains(id)) {
            // Windows' "See fewer" under this group's last card: an open stack.
            auto const& [group, first, lastItem] = candidate->second;
            m_stackOpen.insert(group);
            m_expandedParent[first] = lastItem;
            m_expandedLast.insert(id);
            QueueResort();  // Shown one card at a time, our buttons on it.
        }
        if (candidate != m_candidateLast.end() && !view &&
            m_sizeHooked.insert(Identity(grid)).second) {
            // One-shot: once the area is there the card is handled and the
            // watch removed (a standing watch re-ran the whole pass on
            // every size change of every such card).
            std::weak_ptr<FlatList> weak = weak_from_this();
            auto token = std::make_shared<winrt::event_token>();
            winrt::weak_ref<wuxc::Grid> weakGrid = winrt::make_weak(grid);
            void* gridId = Identity(grid);
            *token = grid.SizeChanged(
                [weak, weakGrid, token, gridId](
                    wf::IInspectable const&, wux::SizeChangedEventArgs const&) {
                    try {
                        auto self = weak.lock();
                        auto g = weakGrid.get();
                        if (!self || !g) {
                            return;
                        }
                        if (!SeeMoreLessIn(g)) {
                            return;  // Not yet.
                        }
                        g.SizeChanged(*token);
                        self->m_sizeHooked.erase(gridId);
                        self->QueueScan();
                    } catch (...) {
                    }
                });
        }
        // Last card of an open stack: Windows' own "See fewer" area hidden
        // by size and clip, which Windows never sets (it keeps setting the
        // button's and area's visibility itself, which undid hiding them).
        if (view && m_collapseGroup) {
            if (auto info = m_carouselOf.find(id);
                info != m_carouselOf.end() &&
                info->second.group == m_collapseGroup &&
                m_expandedLast.contains(id)) {
                m_collapseGroup = nullptr;
                PressNative(view);  // Closes the stack.
                return;
            }
        }
        if (view) {
            void* viewId = Identity(view);
            bool last = m_expandedLast.contains(id);
            auto native = ButtonIn(view);
            // "Flip through stacks": a closed stack ("+N") is opened at once,
            // to be gone through with the arrows.
            if (g_settings.carousel && native && !last) {
                auto group = m_groupOfItem.find(id);
                auto text = ButtonText(native);
                if (group != m_groupOfItem.end() &&
                    !m_stackOpen.contains(group->second) && !text.empty() &&
                    text[0] == L'+' &&
                    m_autoOpened.insert(group->second).second) {
                    PressNative(view);
                }
            }
            // Windows' button look and place, for ours ("+N" or "See fewer").
            if (native && native.ActualHeight() > 0) {
                if (!m_seeFewerLook.known) {
                    QueueScan();  // Apply it to ours too.
                }
                m_seeFewerLook = {true,
                                  native.Padding(),
                                  native.FontSize(),
                                  native.ActualHeight(),
                                  native.CornerRadius(),
                                  native.BorderThickness(),
                                  native.Background(),
                                  native.BorderBrush(),
                                  native.Foreground()};
                if (view.ActualHeight() > 0) {
                    auto p =
                        native.TransformToVisual(grid).TransformPoint({0, 0});
                    double below = view.ActualHeight() -
                                   native.TransformToVisual(view)
                                       .TransformPoint({0, 0})
                                       .Y -
                                   native.ActualHeight();
                    m_seeFewerMargin = {p.X, 0, 0, std::max(0.0, below)};
                }
            }
            if (last) {
                if (native) {
                    if (auto text = ButtonText(native); !text.empty()) {
                        m_seeFewerText = text;
                    }
                }
                if (view.MaxHeight() != 0 || !view.Clip()) {
                    view.MaxHeight(0);
                    view.Clip(
                        wuxm::RectangleGeometry());  // Empty: draws nothing.
                    if (m_hiddenSeeMore.insert(viewId).second) {
                        m_hiddenSeeMoreRefs.push_back(winrt::make_weak(view));
                    }
                }
            } else if (m_hiddenSeeMore.contains(viewId)) {
                // The card is reused: give the area back ("+N" needs it).
                view.ClearValue(wux::FrameworkElement::MaxHeightProperty());
                view.ClearValue(wux::UIElement::ClipProperty());
                m_hiddenSeeMore.erase(viewId);
            }
        }

        // First card of an open stack: our button, in the ItemGrid's last
        // row, where Windows puts its "+N" button.
        wuxc::Button ours{nullptr};
        uint32_t oursAt = 0;
        auto children = grid.Children();
        for (uint32_t i = 0; i < children.Size(); i++) {
            if (auto b = children.GetAt(i).try_as<wuxc::Button>();
                b && b.Tag() &&
                winrt::unbox_value_or<winrt::hstring>(b.Tag(), L"") ==
                    L"nc-see-fewer") {
                ours = b;
                oursAt = i;
                break;
            }
        }
        // (Flipping through stacks: no "See fewer", stacks stay open.)
        bool want = m_expandedParent.contains(id) && !g_settings.carousel;
        if (!want) {
            if (ours) {
                children.RemoveAt(oursAt);
            }
            UpdateCarouselNav(container, grid, id);  // Removes it, if any.
            return;
        }
        if (!ours) {
            ours = wuxc::Button();
            ours.Tag(winrt::box_value(winrt::hstring(L"nc-see-fewer")));
            // The standard button look (same as Windows' own here). Not
            // Windows' button style: its template binds to that button's own
            // data, which ours doesn't have, and it drew nothing.
            ours.DataContext(nullptr);
            int rows = (int)grid.RowDefinitions().Size();
            int cols = (int)grid.ColumnDefinitions().Size();
            wuxc::Grid::SetRow(ours, std::max(0, rows - 1));
            wuxc::Grid::SetColumn(ours, 0);
            wuxc::Grid::SetColumnSpan(ours, std::max(1, cols));
            ours.Margin(m_seeFewerMargin);
            ours.HorizontalAlignment(wux::HorizontalAlignment::Left);
            std::weak_ptr<FlatList> weak = weak_from_this();
            winrt::weak_ref<wux::FrameworkElement> weakC =
                winrt::make_weak(container);
            ours.Click([weak, weakC](wf::IInspectable const&,
                                     wux::RoutedEventArgs const&) {
                auto self = weak.lock();
                auto c = weakC.get();
                if (self && c) {
                    try {
                        self->SeeFewer(c);
                    } catch (...) {
                    }
                }
            });
            children.Append(ours);
            m_seeFewerButtons.push_back(
                winrt::make_weak(ours.as<wux::FrameworkElement>()));
            Wh_Log(L"See fewer added (row %d)", wuxc::Grid::GetRow(ours));
        }
        if (ours.Margin() != m_seeFewerMargin) {
            ours.Margin(m_seeFewerMargin);
        }
        if (auto& look = m_seeFewerLook;
            look.known && ours.Height() != look.height) {
            ours.Padding(look.padding);
            ours.FontSize(look.fontSize);
            ours.Height(look.height);
            ours.MinHeight(0);
            ours.CornerRadius(look.radius);
            ours.BorderThickness(look.border);
            if (look.background) {
                ours.Background(look.background);
            }
            if (look.borderBrush) {
                ours.BorderBrush(look.borderBrush);
            }
            if (look.foreground) {
                ours.Foreground(look.foreground);
            }
        }
        if (winrt::unbox_value_or<winrt::hstring>(ours.Content(), L"") !=
            m_seeFewerText) {
            ours.Content(winrt::box_value(m_seeFewerText));
        }
        UpdateCarouselNav(container, grid, id);
    }

    // On an open stack's card: < k / n > to go through its cards.
    void UpdateCarouselNav(wux::FrameworkElement const& container,
                           wuxc::Grid const& grid,
                           void* id) {
        auto info = m_carouselOf.find(id);
        wuxc::StackPanel nav{nullptr};
        auto children = grid.Children();
        uint32_t navAt = 0;
        for (uint32_t i = 0; i < children.Size(); i++) {
            if (auto p = children.GetAt(i).try_as<wuxc::StackPanel>();
                p && p.Tag() &&
                winrt::unbox_value_or<winrt::hstring>(p.Tag(), L"") ==
                    L"nc-carousel") {
                nav = p;
                navAt = i;
                break;
            }
        }
        if (info == m_carouselOf.end()) {
            if (nav) {
                children.RemoveAt(navAt);
            }
            return;
        }
        if (!nav) {
            nav = wuxc::StackPanel();
            nav.Tag(winrt::box_value(winrt::hstring(L"nc-carousel")));
            nav.Orientation(wuxc::Orientation::Horizontal);
            nav.HorizontalAlignment(wux::HorizontalAlignment::Left);
            nav.VerticalAlignment(wux::VerticalAlignment::Center);
            nav.Spacing(4);
            nav.DataContext(nullptr);
            int rows = (int)grid.RowDefinitions().Size();
            int cols = (int)grid.ColumnDefinitions().Size();
            wuxc::Grid::SetRow(nav, std::max(0, rows - 1));
            wuxc::Grid::SetColumn(nav, 0);
            wuxc::Grid::SetColumnSpan(nav, std::max(1, cols));
            std::weak_ptr<FlatList> weak = weak_from_this();
            winrt::weak_ref<wux::FrameworkElement> weakC =
                winrt::make_weak(container);
            auto arrow = [&](PCWSTR glyph, int step) {
                wuxc::Button b;
                wuxc::FontIcon icon;
                icon.Glyph(glyph);
                icon.FontSize(12);
                b.Content(icon);
                b.Click([weak, weakC, step](wf::IInspectable const&,
                                            wux::RoutedEventArgs const&) {
                    auto self = weak.lock();
                    auto c = weakC.get();
                    if (self && c) {
                        try {
                            if (step) {
                                self->StepCarousel(c, step);
                            } else {
                                self->DismissCard(c);
                            }
                        } catch (...) {
                        }
                    }
                });
                return b;
            };
            wuxc::TextBlock count;
            count.Tag(winrt::box_value(winrt::hstring(L"nc-count")));
            count.VerticalAlignment(wux::VerticalAlignment::Center);
            count.Opacity(0.7);
            count.FontSize(12);
            count.MinWidth(36);
            count.TextAlignment(wux::TextAlignment::Center);
            nav.Children().Append(arrow(L"\uE76B", -1));
            nav.Children().Append(count);
            nav.Children().Append(arrow(L"\uE76C", +1));
            nav.Children().Append(arrow(L"\uE711", 0));  // Dismiss this one.
            children.Append(nav);
            m_seeFewerButtons.push_back(
                winrt::make_weak(nav.as<wux::FrameworkElement>()));
        }
        // Where Windows' "+N" goes, the same button look.
        wux::Thickness margin = m_seeFewerMargin;
        if (nav.Margin() != margin) {
            nav.Margin(margin);
        }
        for (auto child : nav.Children()) {
            auto b = child.try_as<wuxc::Button>();
            if (b && m_seeFewerLook.known &&
                b.Height() != m_seeFewerLook.height) {
                auto& look = m_seeFewerLook;
                b.Height(look.height);
                b.Width(look.height);
                b.MinHeight(0);
                b.MinWidth(0);
                b.Padding({0, 0, 0, 0});
                b.CornerRadius(look.radius);
                b.BorderThickness(look.border);
                if (look.background) {
                    b.Background(look.background);
                }
                if (look.borderBrush) {
                    b.BorderBrush(look.borderBrush);
                }
                if (look.foreground) {
                    b.Foreground(look.foreground);
                }
            }
            if (auto t = child.try_as<wuxc::TextBlock>()) {
                auto text = winrt::to_hstring(info->second.idx + 1) + L" / " +
                            winrt::to_hstring(info->second.count);
                if (t.Text() != text) {
                    t.Text(text);
                }
            }
        }
    }

    // Dismisses the card shown (its own X, which the mod hides on cards):
    // its content fades away first, then the stack's next card fades in in
    // its place, the card staying where it is.
    void DismissCard(wux::FrameworkElement const& container) {
        auto list = m_list.get();
        if (!list) {
            return;
        }
        auto content = FindByName(container, L"NotificationContentView", 150);
        auto x =
            FindByName(content ? content : container, L"DismissButton", 150)
                .try_as<wuxc::Button>();
        if (!x) {
            return;
        }
        auto item = list.ItemFromContainer(container);
        auto info = m_carouselOf.find(Identity(item));
        void* group = info != m_carouselOf.end() ? info->second.group : nullptr;
        std::weak_ptr<FlatList> weak = weak_from_this();
        winrt::weak_ref<wuxc::Button> weakX = winrt::make_weak(x);
        auto dismiss = [weak, weakX, group, item]() {
            auto self = weak.lock();
            auto x = weakX.get();
            auto list = self ? self->m_list.get() : nullptr;
            if (!x || !list) {
                return;
            }
            try {
                self->m_flipTop = self->CardTop(item);
                self->m_flipGroup = group;
                self->m_flipStep = 0;  // Fade in, no slide.
                // Windows slides the dismissed card away (and the header
                // went with it): hidden and flat instead, while its
                // neighbour takes its place.
                self->StopPressMirror();
                if (auto c = list.ContainerFromItem(item)
                                 .try_as<wux::FrameworkElement>()) {
                    c.Opacity(0);
                    c.MaxHeight(0);
                    self->m_dismissingItem = winrt::make_weak(c);
                }
                self->m_dismissing = item;
                self->QueueResort();
                auto peer =
                    wuxap::FrameworkElementAutomationPeer::CreatePeerForElement(
                        x);
                if (auto pattern =
                        peer ? peer.GetPattern(wuxap::PatternInterface::Invoke)
                             : nullptr) {
                    pattern.as<wuxapr::IInvokeProvider>().Invoke();
                }
            } catch (...) {
            }
        };
        auto targets = FlipTargets(container);
        if (targets.empty()) {
            dismiss();
            return;
        }
        auto c = wux::Hosting::ElementCompositionPreview::GetElementVisual(
                     targets[0])
                     .Compositor();
        auto batch =
            c.CreateScopedBatch(wucomp::CompositionBatchTypes::Animation);
        for (auto& e : targets) {
            auto v =
                wux::Hosting::ElementCompositionPreview::GetElementVisual(e);
            auto fade = c.CreateScalarKeyFrameAnimation();
            fade.InsertKeyFrame(1.f, 0.f);
            fade.Duration(std::chrono::milliseconds(150));
            v.StartAnimation(L"Opacity", fade);
        }
        batch.End();
        // Shown again a moment later whatever happens (a reused card would
        // otherwise stay see-through, e.g. the stack's last one dismissed).
        std::vector<winrt::weak_ref<wux::FrameworkElement>> faded;
        for (auto& e : targets) {
            faded.push_back(winrt::make_weak(e));
        }
        auto dispatcher = container.Dispatcher();
        batch.Completed([dispatcher, dismiss, faded](
                            wf::IInspectable const&,
                            wucomp::CompositionBatchCompletedEventArgs const&) {
            dispatcher.RunAsync(wuc::CoreDispatcherPriority::Normal, [dismiss,
                                                                      faded]() {
                dismiss();
                wux::DispatcherTimer timer;
                timer.Interval(std::chrono::milliseconds(600));
                timer.Tick([faded](wf::IInspectable const& sender,
                                   wf::IInspectable const&) {
                    sender.as<wux::DispatcherTimer>().Stop();
                    for (auto& weak : faded) {
                        if (auto e = weak.get()) {
                            auto v = wux::Hosting::ElementCompositionPreview::
                                GetElementVisual(e);
                            v.StopAnimation(L"Opacity");
                            v.Opacity(1);
                        }
                    }
                });
                timer.Start();
            });
        });
    }

    // A card's content, without its plate: what a flip moves and fades.
    static std::vector<wux::FrameworkElement> FlipTargets(
        wux::FrameworkElement const& container) {
        std::vector<wux::FrameworkElement> out;
        for (auto name : {L"NotificationContentView", L"StandardHeroContainer",
                          L"InteractiveGrid", L"HeaderInteractiveGrid"}) {
            auto e = FindByName(container, name, 150);
            if (e && e.ActualHeight() > 0) {
                out.push_back(e);
            }
        }
        return out;
    }

    // Shows the stack's previous/next card in its place.
    void StepCarousel(wux::FrameworkElement const& container, int step) {
        auto list = m_list.get();
        if (!list) {
            return;
        }
        auto info =
            m_carouselOf.find(Identity(list.ItemFromContainer(container)));
        if (info == m_carouselOf.end() || info->second.count < 2) {
            return;
        }
        size_t n = info->second.count;
        m_carousel[info->second.group] = (info->second.idx + n + step) % n;
        m_flipGroup = info->second.group;
        m_flipStep = step;
        m_flipTop = CardTop(list.ItemFromContainer(container));  // Stays put.
        QueueResort();
    }

    // The card an arrow brought in: its content slides in from that side
    // inside the card (which stays put, cut at its edges), fading in, like
    // the settings page does.
    void PlayFlip(wux::FrameworkElement const& container, void* id) {
        if (!m_flipGroup) {
            return;
        }
        auto info = m_carouselOf.find(id);
        if (info == m_carouselOf.end() || info->second.group != m_flipGroup ||
            container.ActualHeight() <= 0) {
            return;
        }
        m_flipGroup = nullptr;
        float from = m_flipStep > 0   ? (float)container.ActualWidth()
                     : m_flipStep < 0 ? (float)-container.ActualWidth()
                                      : 0.f;  // After a dismiss: fades in only.
        for (auto& e : FlipTargets(container)) {
            wux::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(
                e, true);
            auto v =
                wux::Hosting::ElementCompositionPreview::GetElementVisual(e);
            auto c = v.Compositor();
            auto ease = c.CreateCubicBezierEasingFunction({0.215f, 0.61f},
                                                          {0.355f, 1.0f});
            if (from != 0) {
                auto move = c.CreateScalarKeyFrameAnimation();
                move.InsertKeyFrame(0.f, from);
                move.InsertKeyFrame(1.f, 0.f, ease);
                move.Duration(std::chrono::milliseconds(250));
                v.StartAnimation(L"Translation.X", move);
            }
            auto fade = c.CreateScalarKeyFrameAnimation();
            fade.InsertKeyFrame(0.f, 0.f);
            fade.InsertKeyFrame(1.f, 1.f, ease);
            fade.Duration(std::chrono::milliseconds(250));
            v.StartAnimation(L"Opacity", fade);
        }
    }

    static void PressNative(wux::FrameworkElement const& seeMoreLess) {
        if (auto native = ButtonIn(seeMoreLess)) {
            auto peer =
                wuxap::FrameworkElementAutomationPeer::CreatePeerForElement(
                    native);
            if (auto pattern =
                    peer ? peer.GetPattern(wuxap::PatternInterface::Invoke)
                         : nullptr) {
                pattern.as<wuxapr::IInvokeProvider>().Invoke();
            }
        }
    }

    // Presses Windows' own "See fewer" under the stack's last card. That card
    // may not be built (scrolled far out of view): then it's built for a
    // moment and the view put straight back, before anything is drawn.
    void SeeFewer(wux::FrameworkElement const& parentContainer) {
        auto list = m_list.get();
        if (!list) {
            return;
        }
        auto found = m_expandedParent.find(
            Identity(list.ItemFromContainer(parentContainer)));
        if (found == m_expandedParent.end()) {
            return;
        }
        auto last = found->second;
        // Showing another of its cards: show its last one (whose "See
        // fewer" Windows built), then press that once it's there.
        if (auto info = m_carouselOf.find(
                Identity(list.ItemFromContainer(parentContainer)));
            info != m_carouselOf.end() &&
            info->second.idx + 1 != info->second.count) {
            m_carousel[info->second.group] = info->second.count - 1;
            m_collapseGroup = info->second.group;
            QueueResort();
            return;
        }
        auto sv = ListScrollViewer();
        double offset = sv ? sv.VerticalOffset() : 0;
        auto c = list.ContainerFromItem(last).try_as<wux::FrameworkElement>();
        bool moved = false;
        if (!c) {
            list.ScrollIntoView(last);
            list.UpdateLayout();
            c = list.ContainerFromItem(last).try_as<wux::FrameworkElement>();
            moved = true;
        }
        if (auto native = c ? ButtonIn(SeeMoreLessOf(c)) : nullptr) {
            auto peer =
                wuxap::FrameworkElementAutomationPeer::CreatePeerForElement(
                    native);
            if (auto pattern =
                    peer ? peer.GetPattern(wuxap::PatternInterface::Invoke)
                         : nullptr) {
                pattern.as<wuxapr::IInvokeProvider>().Invoke();
            }
        }
        if (moved && sv) {
            sv.ChangeView(nullptr, offset, nullptr, true);
            list.UpdateLayout();
        }
    }

    // Indents a card by narrowing its content (Windows' card view) and
    // moving it right, inside the list item. (A margin on the list item
    // itself moved the item but not the fixed-width card in it, which got
    // cut off on the right.)
    // Returns true when it changed the card (its clip must then be redone).
    bool IndentCard(wux::FrameworkElement const& container, double indent) {
        auto view = FindByClass(container, L"ActionCenter.FlexibleItemView", 8);
        auto presenter = view ? wuxm::VisualTreeHelper::GetParent(view)
                                    .try_as<wux::FrameworkElement>()
                              : nullptr;
        if (!view || !presenter) {
            return false;
        }
        void* id = Identity(view);
        auto saved = m_indented.find(id);
        if (indent <= 0) {
            // Only undo our own indent, back to Windows' own values.
            if (saved != m_indented.end()) {
                view.Margin(saved->second.margin);
                view.Width(saved->second.width);
                view.HorizontalAlignment(saved->second.align);
                m_indented.erase(saved);
                return true;
            }
            return false;
        }
        if (saved == m_indented.end()) {
            saved = m_indented
                        .insert({id,
                                 {view.Margin(), view.Width(),
                                  view.HorizontalAlignment()}})
                        .first;
        }
        double width = presenter.ActualWidth() - indent;
        if (width <= 0) {
            return false;
        }
        auto m = saved->second.margin;
        wux::Thickness want{m.Left + indent, m.Top, m.Right, m.Bottom};
        if (view.Margin() != want || std::isnan(view.Width()) ||
            std::abs(view.Width() - (width - m.Left - m.Right)) > 0.5 ||
            view.HorizontalAlignment() != wux::HorizontalAlignment::Left) {
            view.Margin(want);
            view.Width(width - m.Left - m.Right);
            view.HorizontalAlignment(wux::HorizontalAlignment::Left);
            Remember(view, kIndent);
            return true;
        }
        return false;
    }
    struct SavedIndent {
        wux::Thickness margin;
        double width;
        wux::HorizontalAlignment align;
    };
    std::unordered_map<void*, SavedIndent> m_indented;

    // The accent colour (falls back to a light grey).
    static wuxm::Brush RailBrush() {
        static wuxm::Brush brush{nullptr};
        if (!brush) {
            winrt::Windows::UI::Color c{170, 255, 255, 255};
            try {
                auto v = wux::Application::Current().Resources().Lookup(
                    winrt::box_value(L"SystemAccentColorLight2"));
                c = winrt::unbox_value<winrt::Windows::UI::Color>(v);
            } catch (...) {
            }
            brush = wuxm::SolidColorBrush(c);
        }
        return brush;
    }

    // A notification below a stack's first one: indented, with an accent
    // rail inside its left edge, so it reads as part of the card above.
    bool NestCard(wux::FrameworkElement const& container,
                  wux::FrameworkElement const& card) {
        bool changed = false;
        auto panel = card.try_as<wuxc::Panel>();
        if (!panel) {
            panel =
                wuxm::VisualTreeHelper::GetParent(card).try_as<wuxc::Panel>();
        }
        if (!panel) {
            return changed;
        }
        for (auto child : panel.Children()) {
            if (auto b = child.try_as<wuxc::Border>()) {
                if (b.Tag() && winrt::unbox_value_or<winrt::hstring>(
                                   b.Tag(), L"") == L"nc-flat-rail") {
                    if (b.Margin().Left != 6 || b.Width() != 3) {
                        b.Margin({6, 12, 0, 12});
                        b.Width(3);
                        b.Background(RailBrush());
                        changed = true;
                    }
                    return changed;  // Already there.
                }
            }
        }
        wuxc::Border rail;
        rail.Tag(winrt::box_value(winrt::hstring(L"nc-flat-rail")));
        rail.Width(3);
        rail.CornerRadius({1.5, 1.5, 1.5, 1.5});
        rail.Background(RailBrush());
        rail.HorizontalAlignment(wux::HorizontalAlignment::Left);
        rail.VerticalAlignment(wux::VerticalAlignment::Stretch);
        rail.Margin({6, 12, 0, 12});  // Inside the card, at its left edge.
        rail.IsHitTestVisible(false);
        if (auto grid = panel.try_as<wuxc::Grid>()) {
            wuxc::Grid::SetRowSpan(
                rail, std::max<int>(1, grid.RowDefinitions().Size()));
            wuxc::Grid::SetColumnSpan(
                rail, std::max<int>(1, grid.ColumnDefinitions().Size()));
        }
        panel.Children().Append(rail);
        m_rails.push_back(winrt::make_weak(rail));
        return true;
    }

    bool UnnestCard(wux::FrameworkElement const& container,
                    wux::FrameworkElement const& card) {
        bool changed = false;
        auto panel = card.try_as<wuxc::Panel>();
        if (!panel) {
            panel =
                wuxm::VisualTreeHelper::GetParent(card).try_as<wuxc::Panel>();
        }
        if (panel) {
            auto children = panel.Children();
            for (uint32_t i = children.Size(); i-- > 0;) {
                if (auto b = children.GetAt(i).try_as<wuxc::Border>()) {
                    if (b.Tag() && winrt::unbox_value_or<winrt::hstring>(
                                       b.Tag(), L"") == L"nc-flat-rail") {
                        children.RemoveAt(i);
                        changed = true;
                    }
                }
            }
        }
        return changed;
    }

    void RemoveRails() {
        for (auto& weak : m_rails) {
            if (auto r = weak.get()) {
                if (auto parent = wuxm::VisualTreeHelper::GetParent(r)
                                      .try_as<wuxc::Panel>()) {
                    uint32_t index;
                    if (parent.Children().IndexOf(r, index)) {
                        parent.Children().RemoveAt(index);
                    }
                }
            }
        }
        m_rails.clear();
    }

    // Grouped: when the app groups are the same and only notifications inside
    // them came or went (a stack opened or closed), change just those, group
    // first then list (the order the list expects). A full rebuild flashed
    // every card and jumped the scroll position.
    bool GroupedIncremental(
        std::vector<wf::IInspectable> const& desired,
        std::vector<wf::IInspectable> const& desiredGroups) {
        if (m_groups.Size() != desiredGroups.size()) {
            return false;
        }
        // Match groups by position and shared notifications, not by Windows'
        // group object: Windows remakes those when a stack opens or closes,
        // which forced a full rebuild (cards flashed, the view jumped).
        std::vector<OneItemGroup*> olds;
        std::vector<std::vector<wf::IInspectable>> wants;
        for (uint32_t g = 0; g < m_groups.Size(); g++) {
            auto cvg = m_groups.GetAt(g).try_as<wuxd::ICollectionViewGroup>();
            if (!cvg) {
                return false;
            }
            auto old = winrt::get_self<OneItemGroup>(cvg);
            std::vector<wf::IInspectable> want;
            for (auto const& w : desiredGroups[g]
                                     .as<wuxd::ICollectionViewGroup>()
                                     .GroupItems()) {
                want.push_back(w);
            }
            std::unordered_set<void*> wantIds;
            for (auto& w : want) {
                wantIds.insert(Identity(w));
            }
            bool shares =
                Identity(old->m_group) ==
                Identity(
                    desiredGroups[g].as<wuxd::ICollectionViewGroup>().Group());
            // Kept notifications must stay in the same order.
            std::vector<void*> kept;
            for (auto const& item : old->m_items) {
                if (wantIds.contains(Identity(item))) {
                    kept.push_back(Identity(item));
                    shares = true;
                }
            }
            if (!shares) {
                return false;  // A different app group here: rebuild.
            }
            size_t ki = 0;
            for (auto& w : want) {
                if (ki < kept.size() && Identity(w) == kept[ki]) {
                    ki++;
                }
            }
            if (ki != kept.size()) {
                return false;  // Reordered inside a group: rebuild.
            }
            olds.push_back(old);
            wants.push_back(std::move(want));
        }

        // Apply: per group, removals then insertions, group first then list.
        uint32_t start = 0;
        for (size_t g = 0; g < olds.size(); g++) {
            auto& items = olds[g]->m_items;
            auto& want = wants[g];
            std::unordered_set<void*> wantIds;
            for (auto& w : want) {
                wantIds.insert(Identity(w));
            }
            bool anyKept = false;
            for (auto const& item : items) {
                anyKept |= wantIds.contains(Identity(item));
            }
            if (!anyKept && !want.empty()) {
                // All its cards change (a stack flipped to another card): the
                // new ones go in first, so the group is never empty (its
                // header was taken away and put back, and everything moved).
                uint32_t old = items.Size();
                for (uint32_t k = 0; k < want.size(); k++) {
                    items.InsertAt(k, want[k]);
                    m_flat.InsertAt(start + k, want[k]);
                }
                for (uint32_t k = old; k-- > 0;) {
                    items.RemoveAt((uint32_t)want.size() + k);
                    m_flat.RemoveAt(start + (uint32_t)want.size() + k);
                }
                auto now =
                    desiredGroups[g].as<wuxd::ICollectionViewGroup>().Group();
                m_groupedOf[Identity(now)] = m_groups.GetAt((uint32_t)g);
                start += items.Size();
                continue;
            }
            for (uint32_t k = items.Size(); k-- > 0;) {
                if (!wantIds.contains(Identity(items.GetAt(k)))) {
                    items.RemoveAt(k);
                    m_flat.RemoveAt(start + k);
                }
            }
            for (uint32_t k = 0; k < want.size(); k++) {
                if (k < items.Size() &&
                    Identity(items.GetAt(k)) == Identity(want[k])) {
                    continue;
                }
                items.InsertAt(k, want[k]);
                m_flat.InsertAt(start + k, want[k]);
            }
            auto now =
                desiredGroups[g].as<wuxd::ICollectionViewGroup>().Group();
            m_groupedOf[Identity(now)] = m_groups.GetAt((uint32_t)g);
            start += items.Size();
        }
        if (m_flat.Size() != desired.size()) {
            return false;
        }
        for (uint32_t i = 0; i < desired.size(); i++) {
            if (Identity(m_flat.GetAt(i)) != Identity(desired[i])) {
                return false;
            }
        }
        return true;
    }

    // At the bottom: the newest card stays in view as cards change. Anywhere
    // else (or while a stack opens/closes): the cards on screen stay put.
    // (Keeping the scroll offset instead let the view creep: Windows lays
    // out cards above the view as it goes, each taller than guessed, pushing
    // the ones on screen down, which brought in more cards to lay out.)
    void UpdateScrollMode() {
        auto list = m_list.get();
        auto stack = list
                         ? list.ItemsPanelRoot().try_as<wuxc::ItemsStackPanel>()
                         : nullptr;
        if (!stack) {
            return;
        }
        auto sv = ListScrollViewer();
        bool atBottom = !sv || sv.VerticalOffset() >= sv.ScrollableHeight() - 2;
        auto mode = atBottom && GetTickCount64() >= m_holdScrollUntil
                        ? wuxc::ItemsUpdatingScrollMode::KeepLastItemInView
                        : wuxc::ItemsUpdatingScrollMode::KeepItemsInView;
        if (stack.ItemsUpdatingScrollMode() != mode) {
            stack.ItemsUpdatingScrollMode(mode);
            Remember(stack, kCache);
        }
    }

    // Soft top edge: each app header and card starts fading a little before
    // it reaches the top of the list (kFadeLead), and is fully gone once
    // most of it is past. A group's first card fades with its header, as
    // one piece.
    // Run on the composition layer, tied to the scroll position, so it's
    // smooth on every frame while scrolling (XAML only learns the scroll
    // position now and then, which made the fade step). On the element
    // inside each list item: the item's own opacity is the slides'.
    static constexpr float kFadeLead = 48;

    void UpdateTopFade() {
        auto list = m_list.get();
        auto panel = list ? list.ItemsPanelRoot() : nullptr;
        auto sv = ListScrollViewer();
        if (!panel || !sv) {
            return;
        }
        if (!m_scrollProps) {
            m_scrollProps = wux::Hosting::ElementCompositionPreview::
                GetScrollViewerManipulationPropertySet(sv);
        }
        double offset = sv.VerticalOffset();
        auto topOf = [&](wux::UIElement const& e) {
            return e.TransformToVisual(list).TransformPoint({0, 0}).Y;
        };
        // Each piece: its top with no scrolling, and how far past the top
        // it's gone when fully faded.
        struct Piece {
            wux::FrameworkElement e{nullptr};
            float base, len;
        };
        std::vector<Piece> pieces;
        std::unordered_map<void*, Piece> headers;
        for (auto child : panel.Children()) {
            auto fe = child.try_as<wux::FrameworkElement>();
            if (!fe || fe.ActualHeight() <= 0 ||
                list.IndexFromContainer(fe) < 0) {
                continue;  // Headers below; recycled ones skipped.
            }
            try {
                double top = topOf(fe);
                double bottom = top + fe.ActualHeight();
                if (IsFirstInGroup(Identity(list.ItemFromContainer(fe)))) {
                    if (auto h = list.GroupHeaderContainerFromItemContainer(fe)
                                     .try_as<wux::FrameworkElement>()) {
                        top = topOf(h);  // With its header, as one piece.
                        Piece hp{h, (float)(top + offset),
                                 (float)std::max(32.0, (bottom - top) * 0.6)};
                        headers[Identity(h)] = hp;
                    }
                }
                pieces.push_back({fe, (float)(top + offset),
                                  (float)std::max(32.0, (bottom - top) * 0.6)});
            } catch (...) {
            }
        }
        for (auto child : panel.Children()) {
            auto fe = child.try_as<wux::FrameworkElement>();
            if (!fe || fe.ActualHeight() <= 0 ||
                !child.try_as<wuxc::ListViewHeaderItem>()) {
                continue;
            }
            if (auto it = headers.find(Identity(fe)); it != headers.end()) {
                pieces.push_back(it->second);
            } else {
                try {
                    pieces.push_back(
                        {fe, (float)(topOf(fe) + offset),
                         (float)std::max(32.0, fe.ActualHeight())});
                } catch (...) {
                }
            }
        }
        for (auto& piece : pieces) {
            auto target = FirstChildElement(piece.e);
            if (!target) {
                continue;
            }
            void* id = Identity(target);
            auto found = m_fadeBase.find(id);
            if (found != m_fadeBase.end() &&
                std::abs(found->second.first - piece.base) < 0.5f &&
                std::abs(found->second.second - piece.len) < 0.5f) {
                continue;  // Already running with this position.
            }
            auto v = wux::Hosting::ElementCompositionPreview::GetElementVisual(
                target);
            auto e = v.Compositor().CreateExpressionAnimation(
                L"Clamp((base + s.Translation.Y + len) / (lead + len), 0, 1)");
            e.SetReferenceParameter(L"s", m_scrollProps);
            e.SetScalarParameter(L"base", piece.base);
            e.SetScalarParameter(L"len", piece.len);
            e.SetScalarParameter(L"lead", kFadeLead);
            v.StartAnimation(L"Opacity", e);
            if (found == m_fadeBase.end()) {
                m_fadeTargets.push_back(
                    winrt::make_weak(target.as<wux::UIElement>()));
            }
            m_fadeBase[id] = {piece.base, piece.len};
        }
    }

    void RemoveTopFade() {
        for (auto& weak : m_fadeTargets) {
            if (auto e = weak.get()) {
                auto v =
                    wux::Hosting::ElementCompositionPreview::GetElementVisual(
                        e);
                v.StopAnimation(L"Opacity");
                v.Opacity(1);
            }
        }
        m_fadeTargets.clear();
        m_fadeBase.clear();
        m_scrollProps = nullptr;
    }

    // The list grew while the view was at the bottom: back to the bottom.
    void StayAtBottom() {
        if (!m_wasAtBottom || GetTickCount64() < m_holdScrollUntil ||
            GetTickCount64() < m_anchorUntil) {
            return;
        }
        auto sv = ListScrollViewer();
        if (sv && sv.VerticalOffset() < sv.ScrollableHeight() - 2) {
            sv.ChangeView(nullptr, sv.ScrollableHeight(), nullptr, true);
        }
    }

    // For a moment after a stack opens/closes, nothing scrolls on its own
    // (the anchor card is held by LockAnchor).
    void HoldScroll() {
        m_holdScrollUntil = GetTickCount64() + 1100;
        auto list = m_list.get();
        if (!list) {
            return;
        }
        UpdateScrollMode();
    }

    double DistanceFromBottom() {
        if (auto sv = ListScrollViewer()) {
            return std::max(0.0, sv.ScrollableHeight() - sv.VerticalOffset());
        }
        return 0;
    }

    // After a rebuild, scroll back to the same distance from the bottom.
    void KeepDistanceFromBottom(double fromBottom) {
        auto list = m_list.get();
        if (!list || m_hidden) {
            return;
        }
        std::weak_ptr<FlatList> weak = weak_from_this();
        list.Dispatcher().RunAsync(
            winrt::Windows::UI::Core::CoreDispatcherPriority::High,
            [weak, fromBottom]() {
                auto self = weak.lock();
                if (!self) {
                    return;
                }
                try {
                    if (auto list = self->m_list.get()) {
                        list.UpdateLayout();
                    }
                    if (auto sv = self->ListScrollViewer()) {
                        double y =
                            std::max(0.0, sv.ScrollableHeight() - fromBottom);
                        sv.ChangeView(nullptr, y, nullptr, true);
                    }
                } catch (...) {
                }
            });
    }

    // ---- Cards gliding into place after a card is dismissed ----

    // Every card and app header on screen with its top in the window.
    void ForEachShown(std::function<void(wux::UIElement const&, double)> f) {
        auto list = m_list.get();
        auto panel = list ? list.ItemsPanelRoot() : nullptr;
        if (!panel) {
            return;
        }
        std::unordered_set<void*> seen;
        auto visit = [&](wux::UIElement const& e) {
            auto fe = e.try_as<wux::FrameworkElement>();
            if (!fe || fe.ActualHeight() <= 0 ||
                fe.Visibility() != wux::Visibility::Visible ||
                !seen.insert(Identity(e)).second) {
                return;
            }
            try {
                f(e, e.TransformToVisual(nullptr).TransformPoint({0, 0}).Y);
            } catch (...) {
            }
        };
        for (auto child : panel.Children()) {
            if (list.IndexFromContainer(child) < 0) {
                continue;  // Recycled container.
            }
            visit(child);
            if (auto h = list.GroupHeaderContainerFromItemContainer(child)
                             .try_as<wux::UIElement>()) {
                visit(h);
            }
        }
    }

    std::unordered_map<void*, double> ScreenTops() {
        std::unordered_map<void*, double> tops;
        ForEachShown(
            [&](wux::UIElement const& e, double y) { tops[Identity(e)] = y; });
        return tops;
    }

    // Starts each card where it was and lets it glide to where it is now.
    // Cards that just came into view above the ones already showing came
    // along with them: they start shifted the same way.
    void GlideMoved(std::unordered_map<void*, double> const& before) {
        auto list = m_list.get();
        if (!list) {
            return;
        }
        list.UpdateLayout();
        StayAtBottom();  // Now, not after: that jump would show.
        list.UpdateLayout();
        std::vector<std::pair<wux::UIElement, double>> now;
        double topY = INFINITY, topShift = 0;
        ForEachShown([&](wux::UIElement const& e, double y) {
            now.push_back({e, y});
            auto it = before.find(Identity(e));
            if (it != before.end() && y < topY) {
                topY = y;
                topShift = it->second - y;
            }
        });
        int moved = 0;
        for (auto& [e, y] : now) {
            auto it = before.find(Identity(e));
            double shift = it != before.end() ? it->second - y
                           : y < topY         ? topShift
                                              : 0;
            if (std::abs(shift) > 0.5) {
                Slide(e, (float)shift, 0, 1, 1, 300);
                moved++;
            }
        }
        if (moved) {
            Wh_Log(L"Dismissed: %d cards glide into place", moved);
        }
    }

    // ---- Stack open/close slides ----
    // On the cards' composition visuals (Translation and Opacity), never on
    // their CompositeTransform: Windows animates that one itself (stacks,
    // Clear all), and sharing it left cards offset (uneven gaps).

    static wucomp::ScalarKeyFrameAnimation
    SlideKeys(wucomp::Compositor const& c, float from, float to, int ms) {
        auto a = c.CreateScalarKeyFrameAnimation();
        a.InsertKeyFrame(0.f, from);
        // Windows' standard curve: eases in and out, no sudden start.
        a.InsertKeyFrame(
            1.f, to,
            c.CreateCubicBezierEasingFunction({0.33f, 0.0f}, {0.2f, 1.0f}));
        a.Duration(std::chrono::milliseconds(ms));
        return a;
    }

    static void Slide(wux::UIElement const& e,
                      float fromY,
                      float toY,
                      float fromO,
                      float toO,
                      int ms) {
        wux::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(e,
                                                                         true);
        auto v = wux::Hosting::ElementCompositionPreview::GetElementVisual(e);
        auto c = v.Compositor();
        v.StartAnimation(L"Translation.Y", SlideKeys(c, fromY, toY, ms));
        if (fromO != toO) {
            v.StartAnimation(L"Opacity", SlideKeys(c, fromO, toO, ms));
        }
    }

    // Newly opened cards slide down from under the card above.
    void SlideInIfNew(wux::FrameworkElement const& container, void* item) {
        if (!m_slideIn.contains(item) || m_hidden || m_settling) {
            return;
        }
        if (container.ActualHeight() <= 0) {
            return;  // Not laid out yet; next pass.
        }
        m_slideIn.erase(item);
        Slide(container, (float)(-container.ActualHeight() * 0.5), 0, 0, 1,
              260);
    }

    // Corner buttons on a card (its own "…", "—" and X, top right) are hidden:
    // only the app header has them. They're made when the pointer comes over
    // the card, so this also runs then. The time's ⌄ and "See fewer" (left
    // side / lower down) stay.
    bool HideCardCornerButtons(wux::FrameworkElement const& container) {
        double w = container.ActualWidth();
        if (w <= 0) {
            return false;
        }
        bool changed = false;
        std::vector<wux::DependencyObject> stack{container};
        int budget = 500;
        while (!stack.empty() && budget-- > 0) {
            auto node = stack.back();
            stack.pop_back();
            if (auto b = node.try_as<wuxc::Primitives::ButtonBase>()) {
                wf::Point p{0, 0};
                try {
                    p = b.TransformToVisual(container).TransformPoint({0, 0});
                } catch (...) {
                    continue;
                }
                bool corner = p.X >= w * 0.55 && p.Y <= 72;
                // Scaled to nothing (Windows' hover animation sets their
                // opacity, which would win over ours).
                if (corner &&
                    (b.IsHitTestVisible() ||
                     !b.RenderTransform().try_as<wuxm::ScaleTransform>())) {
                    wuxm::ScaleTransform none;
                    none.ScaleX(0);
                    none.ScaleY(0);
                    b.RenderTransform(none);
                    b.IsHitTestVisible(false);
                    Remember(b, kHidden | kTransform);
                    changed = true;
                }
                continue;
            }
            int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
            for (int i = count - 1; i >= 0; i--) {
                stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
            }
        }
        if (!m_cornerHooked.contains(Identity(container))) {
            m_cornerHooked.insert(Identity(container));
            std::weak_ptr<FlatList> weak = weak_from_this();
            winrt::weak_ref<wux::FrameworkElement> weakC =
                winrt::make_weak(container);
            auto handler = wuxi::PointerEventHandler(
                [weak, weakC](wf::IInspectable const&,
                              wuxi::PointerRoutedEventArgs const&) {
                    auto self = weak.lock();
                    auto c = weakC.get();
                    if (!self || !c) {
                        return;
                    }
                    c.Dispatcher().RunAsync(
                        winrt::Windows::UI::Core::CoreDispatcherPriority::Low,
                        [weak, weakC]() {
                            auto self = weak.lock();
                            auto c = weakC.get();
                            if (self && c) {
                                try {
                                    self->HideCardCornerButtons(c);
                                } catch (...) {
                                }
                            }
                        });
                });
            container.AddHandler(wux::UIElement::PointerEnteredEvent(),
                                 winrt::box_value(handler), true);
        }
        return changed;
    }

    bool StyleCard(wuxc::ListViewBase const& list,
                   wux::UIElement const& containerElement) {
        auto container = containerElement.try_as<wux::FrameworkElement>();
        if (!container) {
            return false;
        }
        bool changed = false;

        // The element drawing the native card background.
        wux::FrameworkElement root =
            FindByClass(container, L"ActionCenter.FlexibleItemView");
        if (!root) {
            root = FirstChildElement(container);
        }
        wux::FrameworkElement card{nullptr};
        Look look;
        std::vector<wux::DependencyObject> stack;
        if (root) {
            stack.push_back(root);
        }
        int budget = 40;
        while (!stack.empty() && budget-- > 0) {
            auto node = stack.back();
            stack.pop_back();
            auto fe = node.try_as<wux::FrameworkElement>();
            if (fe && GetLook(fe, look)) {
                card = fe;
                break;
            }
            int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
            for (int i = count - 1; i >= 0; i--) {
                stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
            }
        }
        // Windows' Border#ItemOpaquePlating is what its swipe slides, so the
        // card look goes on the plating, with Windows' own plating colour
        // kept as a layer inside it: same colour, and the card slides as one.
        if (root) {
            if (auto plating = FindByName(root, L"ItemOpaquePlating", 300)
                                   .try_as<wuxc::Border>()) {
                if (card && plating != card) {
                    static wuxm::SolidColorBrush clearBrush{
                        winrt::Windows::UI::Colors::Transparent()};
                    SetLook(card, clearBrush, clearBrush, {0, 0, 0, 0},
                            look.radius);
                    Remember(card, kShape | kBrushes);
                }
                if (!plating.Child()) {
                    // Windows' plating colour, as a layer inside the plating.
                    wuxc::Border layer;
                    layer.Tag(
                        winrt::box_value(winrt::hstring(L"nc-flat-plate")));
                    layer.Background(plating.Background());
                    layer.IsHitTestVisible(false);
                    plating.Child(layer);
                    m_plateLayers.push_back(winrt::make_weak(plating));
                }
                if (auto layer = plating.Child().try_as<wuxc::Border>()) {
                    layer.CornerRadius(plating.CornerRadius());
                }
                card = plating;
            }
        }
        if (!card) {
            return false;
        }
        // The card's own corner buttons: only the app header shows them.
        if (HideCardCornerButtons(container)) {
            changed = true;
        }
        // Windows' own swipe and X buttons are left alone. Pressing a card
        // is still watched: to hold it in place, and for the header mirror.
        HookPress(container);

        // No hover/pressed fill on the list item itself: it's a plain
        // rectangle behind the rounded card, and while a card was dragged it
        // showed as a dark block where the card had been.
        if (wuxm::VisualTreeHelper::GetChildrenCount(container) > 0) {
            if (auto presenter =
                    wuxm::VisualTreeHelper::GetChild(container, 0)
                        .try_as<wuxc::Primitives::ListViewItemPresenter>()) {
                static wuxm::SolidColorBrush clear{
                    winrt::Windows::UI::Colors::Transparent()};
                if (presenter.PressedBackground() != clear) {
                    presenter.PointerOverBackground(clear);
                    presenter.PressedBackground(clear);
                    presenter.SelectedBackground(clear);
                    presenter.SelectedPointerOverBackground(clear);
                    presenter.SelectedPressedBackground(clear);
                    Remember(presenter, kPresenter);
                }
            }
        }

        // Remember the native shape before we change it.
        if (!m_haveNativeShape) {
            m_haveNativeShape = true;
            m_radius =
                std::max({look.radius.TopLeft, look.radius.BottomLeft, 8.0});
            m_thickness = look.thickness;
            m_nativeBorder = look.border;
        }
        double r = m_radius;
        wuxm::Brush outline = m_nativeBorder;
        wux::Thickness thickness = m_thickness;
        CalendarOutline(outline, thickness, r);

        // Notification: square top, rounded bottom, gap below. With app
        // grouping, only a group's first notification joins the header; the
        // rest are whole cards of their own.
        bool joined = true;
        bool nested = false;
        try {
            void* item = Identity(list.ItemFromContainer(container));
            joined = IsFirstInGroup(item);
            nested = IsNested(item);
        } catch (...) {
        }
        wux::Thickness cardThickness = thickness;
        wux::CornerRadius cardRadius{r, r, r, r};
        if (joined) {
            cardThickness.Top = 0;
            cardRadius = {0, 0, r, r};
        }
        wuxm::Brush headerBrush{nullptr}, contentBrush{nullptr};
        CalendarBrushes(list, headerBrush, contentBrush);
        // The calendar's own brushes, layered the way the calendar layers
        // them: its background, with its body's background on top. (A
        // blended copy never quite matched.)
        auto overlay = m_calendarOverlay;
        if (overlay && IsVisibleBrush(headerBrush)) {
            contentBrush = headerBrush;
            if (auto plate = card.try_as<wuxc::Border>();
                plate &&
                std::wstring_view(plate.Name()) == L"ItemOpaquePlating") {
                // The card is the plating; overlay as its inner layer.
                auto layer = plate.Child().try_as<wuxc::Border>();
                if (!layer || !layer.Tag()) {
                    layer = wuxc::Border();
                    layer.Tag(
                        winrt::box_value(winrt::hstring(L"nc-flat-plate")));
                    layer.IsHitTestVisible(false);
                    plate.Child(layer);
                    m_plateLayers.push_back(winrt::make_weak(plate));
                }
                if (layer.Background() != overlay) {
                    layer.Background(overlay);
                }
                layer.CornerRadius(cardRadius);
            }
        }
        wuxm::Brush bubble = contentBrush;
        bool ownBrush = bubble != look.background;
        if (look.radius != cardRadius || look.thickness != cardThickness ||
            ownBrush || look.border != outline) {
            if (SetLook(card, ownBrush ? bubble : look.background, outline,
                        cardThickness, cardRadius)) {
                Remember(card, ownBrush ? (kShape | kBrushes) : kShape);
                changed = true;
            }
        }
        changed |= FitImages(container, card);

        // Cut everything off at the card's own edges (previews used to
        // spill past them).
        double cardX = 0;
        bool haveX = LayoutX(card, container, cardX);
        if (haveX && card.ActualWidth() > 0 && card.ActualHeight() > 0) {
            // Sideways only: the card grows when a notification is
            // expanded, and a fixed height cut that content off.
            float railRoom = 0.0f;
            wf::Rect rect{(float)cardX - railRoom, -10000.0f,
                          (float)card.ActualWidth() + railRoom, 100000.0f};
            auto clip = container.Clip();
            auto current = clip ? clip.Rect() : wf::Rect{};
            if (!clip || std::abs(current.X - rect.X) > 0.5f ||
                std::abs(current.Width - rect.Width) > 0.5f ||
                std::abs(current.Height - rect.Height) > 0.5f) {
                wuxm::RectangleGeometry geometry;
                geometry.Rect(rect);
                container.Clip(geometry);
                Remember(container, kClip);
                changed = true;  // Check again after layout.
            }
        }

        auto m = container.Margin();
        wux::Thickness wantMargin{0, 0, m.Right, (double)g_settings.gap};
        // A negative margin is Windows tucking a collapsed stack's cards
        // under the first one ("+2 notifications"). Replacing it left an
        // empty gap the size of those cards, pushing the stack to the top.
        bool stacked = m.Top < 0 || m.Bottom < 0;
        if (!stacked && (m.Left != wantMargin.Left || m.Top != wantMargin.Top ||
                         m.Bottom != wantMargin.Bottom)) {
            container.Margin(wantMargin);
            Remember(container, kMargin);
            changed = true;
        }

        // Header: same background/border, rounded top, aligned to the card.
        if (!joined) {
            // A notification opened from a stack: a thin rail inside its left
            // edge, so it reads as part of the card above.
            if (nested ? NestCard(container, card)
                       : UnnestCard(container, card)) {
                changed = true;
            }
            return changed;  // Its group's header sits above the first card.
        }
        if (UnnestCard(container, card)) {  // Reused for a first card.
            changed = true;
        }
        auto header = list.GroupHeaderContainerFromItemContainer(container)
                          .try_as<wux::FrameworkElement>();
        if (!header || !haveX || header.ActualWidth() <= 0 ||
            card.ActualWidth() <= 0) {
            return changed;
        }
        auto headerRoot = FirstChildElement(header);
        if (!headerRoot) {
            headerRoot = header;
        }
        wux::Thickness headerThickness = thickness;
        headerThickness.Bottom = 0;
        Look headerLook;
        GetLook(headerRoot, headerLook);
        if (headerLook.background != headerBrush ||
            headerLook.thickness != headerThickness ||
            headerLook.border != outline) {
            if (SetLook(headerRoot, headerBrush, outline, headerThickness,
                        {r, r, 0, 0})) {
                Remember(headerRoot, kShape | kBrushes);
                changed = true;
            }
        }

        // Header and card share the list's width: line the header up with
        // the card using the card's place inside its own container.
        auto hm = header.Margin();
        auto cm = container.Margin();
        double left = cm.Left + cardX;
        double right =
            cm.Right + container.ActualWidth() - (cardX + card.ActualWidth());
        if (left < 0 || right < 0) {
            return changed;
        }
        // Card edges inside the panel, for the header row. Only from cards
        // that are fully laid out (a half-laid-out one once measured 129 px
        // wide and squeezed the header row into a tall block).
        if (auto panel = FindPanel(list);
            panel && card.ActualWidth() > panel.ActualWidth() * 0.8) {
            auto p = card.TransformToVisual(panel).TransformPoint({0, 0});
            double l = p.X;
            double r = panel.ActualWidth() - (p.X + card.ActualWidth());
            if (std::abs(l) < 40 && std::abs(r) < 40) {
                t_cardLeft = std::max(0.0, l);
                t_cardRight = std::max(0.0, r);
            }
        }
        if (std::abs(hm.Left - left) > 0.5 ||
            std::abs(hm.Right - right) > 0.5 || hm.Top != 0 ||
            hm.Bottom != -2) {
            // -2 bottom: the card overlaps the header slightly, hiding the
            // seam line between them.
            header.Margin({left, 0, right, -2});
            Remember(header, kMargin);
            changed = true;
        }
        return changed;
    }

    void RestoreTexts() {
        for (auto& [id, entry] : m_originalTexts) {
            if (auto tb = entry.first.get()) {
                tb.Text(entry.second);
            }
        }
        m_originalTexts.clear();
    }

    // Base background: the panel's acrylic (taken when it was made
    // transparent), else a standard Windows 11 acrylic.
    wuxm::Brush BaseBrush(wuxc::ListViewBase const& list) {
        if (t_panelBrush) {
            return t_panelBrush;
        }
        if (!m_fallbackBubble) {
            bool dark = list.ActualTheme() == wux::ElementTheme::Dark;
            wuxm::AcrylicBrush brush;
            brush.BackgroundSource(wuxm::AcrylicBackgroundSource::HostBackdrop);
            brush.TintColor(
                dark ? winrt::Windows::UI::Color{255, 32, 32, 32}
                     : winrt::Windows::UI::Color{255, 243, 243, 243});
            brush.TintOpacity(0.7);
            brush.FallbackColor(
                dark ? winrt::Windows::UI::Color{255, 44, 44, 44}
                     : winrt::Windows::UI::Color{255, 249, 249, 249});
            m_fallbackBubble = brush;
        }
        return m_fallbackBubble;
    }

    // Header and content brushes, taken from the calendar: its panel
    // background for the header (darker), with the calendar body's lighter
    // layer for the content. Read each time, so theme changes follow.
    void CalendarBrushes(wuxc::ListViewBase const& list,
                         wuxm::Brush& header,
                         wuxm::Brush& content) {
        auto calendar = m_calendarGrid.get();
        if (!calendar && !m_calendarSearched) {
            m_calendarSearched = true;
            wux::DependencyObject up = list;
            for (int i = 0; i < 12 && up && !calendar; i++) {
                up = wuxm::VisualTreeHelper::GetParent(up);
                if (up) {
                    calendar = FindByName(up, L"CalendarCenterGrid", 600);
                }
            }
            if (calendar) {
                m_calendarGrid = winrt::make_weak(calendar);
                if (auto sv =
                        FindByName(calendar, L"CalendarControlScrollViewer")) {
                    m_calendarBody = winrt::make_weak(sv);
                }
                Wh_Log(L"Calendar found, body layer: %d",
                       (int)(bool)m_calendarBody.get());
            } else {
                Wh_Log(L"Calendar not found, using panel background");
            }
        }

        header = nullptr;
        if (auto grid = calendar ? calendar.try_as<wuxc::Panel>() : nullptr) {
            header = grid.Background();
            t_calendarBrush = header;
        }
        if (!IsVisibleBrush(header)) {
            header = BaseBrush(list);
        }

        wuxm::Brush overlay{nullptr};
        if (auto body = m_calendarBody.get()) {
            if (auto control = body.try_as<wuxc::Control>()) {
                overlay = control.Background();
            }
        }

        // Cache the blend so the same brush object is reused.
        if (header != m_blendBase || overlay != m_blendOverlay ||
            !m_blendResult) {
            m_blendBase = header;
            m_blendOverlay = overlay;
            m_blendResult = BlendBrush(header, overlay);
        }
        content = m_blendResult;
        m_calendarOverlay = overlay;
    }

    // The calendar's outline (its thin light border), its thickness and corner
    // radius, for the cards. Looked for on the calendar panel and the layers
    // just around it.
    void CalendarOutline(wuxm::Brush& brush,
                         wux::Thickness& thickness,
                         double& radius) {
        wux::DependencyObject node = m_calendarGrid.get();
        for (int i = 0; i < 3 && node; i++) {
            if (auto fe = node.try_as<wux::FrameworkElement>()) {
                Look look;
                GetLook(fe, look);
                bool hasBorder =
                    IsVisibleBrush(look.border) &&
                    (look.thickness.Left > 0 || look.thickness.Top > 0);
                if (hasBorder) {
                    brush = look.border;
                    thickness = look.thickness;
                    if (look.radius.TopLeft > 0) {
                        radius = look.radius.TopLeft;
                    }
                    t_outlineBrush = brush;
                    t_outlineRadius = radius;
                    if (!m_outlineLogged) {
                        m_outlineLogged = true;
                        Wh_Log(L"Calendar outline from %s #%s",
                               winrt::get_class_name(fe).c_str(),
                               fe.Name().c_str());
                    }
                    return;
                }
            }
            node = wuxm::VisualTreeHelper::GetParent(node);
        }
    }

    // Hides the list while Windows fills it and the mod styles the cards,
    // so nothing pops in on open.
    void HideUntilReady() {
        auto list = m_list.get();
        if (!list) {
            return;
        }
        list.Opacity(0);
        m_hidden = true;
        m_wasAtBottom = true;  // Opens at the bottom.
        m_autoOpened.clear();  // Stacks Windows closed are opened again.
        m_settling = false;
        m_hiddenAt = GetTickCount64();

        m_slideIn.clear();
        m_pinnedBitmaps.clear();
        m_pinnedRefs.clear();
        m_quietScans = 0;

        // Check every 50 ms until shown; it's always shown within 2.5 s.
        if (!m_revealTimer) {
            m_revealTimer = wux::DispatcherTimer();
            m_revealTimer.Interval(std::chrono::milliseconds(50));
            std::weak_ptr<FlatList> weak = weak_from_this();
            m_revealTimer.Tick(
                [weak](wf::IInspectable const&, wf::IInspectable const&) {
                    auto self = weak.lock();
                    if (!self) {
                        return;
                    }
                    try {
                        self->Scan();
                    } catch (...) {
                    }
                    ULONGLONG hiddenFor = GetTickCount64() - self->m_hiddenAt;
                    if (self->m_hidden && hiddenFor > 3000) {
                        self->Reveal();
                        if (hiddenFor > 4300) {
                            self->ShowIfSettled(false);
                        }
                    }
                    if (!self->m_hidden) {
                        self->m_revealTimer.Stop();
                    }
                });
        }
        m_revealTimer.Start();
    }

    // Phase 1: final order and scroll, still hidden. The cards that land in
    // new slots get styled over the next passes; ShowIfSettled waits.
    void Reveal() {
        if (m_settling) {
            return;
        }
        // Final order, with every card rebuilt from scratch in its place (still
        // hidden): cards that got moved while their icons were loading
        // showed them blank, black or wrong.
        try {
            Resort(true);
        } catch (...) {
            Wh_Log(L"Final rebuild failed %08X", winrt::to_hresult());
        }
        if (auto list = m_list.get()) {
            if (m_flat.Size() > 0) {
                try {
                    list.UpdateLayout();
                    list.ScrollIntoView(m_flat.GetAt(m_flat.Size() - 1));
                } catch (...) {
                }
            }
        }
        m_settling = true;
        m_settleStart = GetTickCount64();
        QueueScan();  // Don't wait for the 50 ms timer.
    }

    // Phase 2: show once a pass changes nothing and every card on screen
    // has its header and icons (at most 1.2 s later).
    void ShowIfSettled(bool changedThisScan) {
        if (!m_settling) {
            return;
        }
        bool timedOut = GetTickCount64() - m_settleStart >= 1200;
        m_settleQuiet =
            changedThisScan || !HeadersReady() ? 0 : m_settleQuiet + 1;
        if (m_settleQuiet < 1 && !timedOut) {
            return;
        }
        m_settleQuiet = 0;
        if (auto list = m_list.get()) {
            list.Opacity(1);
        }
        m_settling = false;
        m_hidden = false;
        Wh_Log(L"Shown %llu ms after opening (%u cards)",
               GetTickCount64() - m_hiddenAt, m_flat.Size());
    }

    void RevealIfReady(bool changedThisScan) {
        if (!m_hidden) {
            return;
        }
        m_quietScans = changedThisScan ? 0 : m_quietScans + 1;
        // Windows' groups are already in order (just reversed): nothing to
        // wait for but the list matching them. (Empty: a pass longer, in case
        // Windows is still adding them.)
        bool ready = m_source && m_flat.Size() + m_leftOut == m_source.Size() &&
                     m_quietScans >= (m_flat.Size() ? 1 : 2);
        if (ready || GetTickCount64() - m_hiddenAt > 3000) {
            Reveal();
        }
    }

    // The list's own scroll viewer.
    wuxc::ScrollViewer ListScrollViewer() {
        if (auto sv = m_scrollViewer.get()) {
            return sv;
        }
        auto list = m_list.get();
        if (!list) {
            return nullptr;
        }
        std::vector<wux::DependencyObject> stack{list};
        int budget = 50;
        while (!stack.empty() && budget-- > 0) {
            auto node = stack.back();
            stack.pop_back();
            if (auto sv = node.try_as<wuxc::ScrollViewer>()) {
                m_scrollViewer = winrt::make_weak(sv);
                // Cards grow after they're laid out (images loading, "+N"
                // buttons appearing, the mod's styling): the list gets
                // taller below the view, and the newest card was cut off at
                // the bottom. At the bottom, it stays at the bottom.
                {
                    std::weak_ptr<FlatList> weak = weak_from_this();
                    auto onGrow = [weak](wux::DependencyObject const& d,
                                         wux::DependencyProperty const&) {
                        try {
                            auto self = weak.lock();
                            if (!self) {
                                return;
                            }
                            d.Dispatcher().RunAsync(
                                wuc::CoreDispatcherPriority::High, [weak]() {
                                    try {
                                        if (auto self = weak.lock()) {
                                            self->StayAtBottom();
                                        }
                                    } catch (...) {
                                    }
                                });
                        } catch (...) {
                        }
                    };
                    // The user scrolling up lets go of the bottom.
                    m_wheelHandler = winrt::box_value(wuxi::PointerEventHandler(
                        [weak](wf::IInspectable const&,
                               wuxi::PointerRoutedEventArgs const& e) {
                            try {
                                if (auto self = weak.lock();
                                    self && e.GetCurrentPoint(nullptr)
                                                    .Properties()
                                                    .MouseWheelDelta() > 0) {
                                    self->m_wasAtBottom = false;
                                }
                            } catch (...) {
                            }
                        }));
                    sv.AddHandler(wux::UIElement::PointerWheelChangedEvent(),
                                  m_wheelHandler, true);
                    m_dmToken = sv.DirectManipulationStarted(
                        [weak](wf::IInspectable const&,
                               wf::IInspectable const&) {
                            if (auto self = weak.lock()) {
                                self->m_wasAtBottom = false;  // Touch/pen pan.
                            }
                        });
                    m_extentToken = sv.RegisterPropertyChangedCallback(
                        wuxc::ScrollViewer::ExtentHeightProperty(), onGrow);
                    m_viewportToken = sv.RegisterPropertyChangedCallback(
                        wuxc::ScrollViewer::ViewportHeightProperty(), onGrow);
                }
                std::weak_ptr<FlatList> weak = weak_from_this();
                m_viewChangedToken = sv.ViewChanged(
                    [weak](wf::IInspectable const&,
                           wuxc::ScrollViewerViewChangedEventArgs const&) {
                        // An exception escaping an event handler crashes
                        // ShellExperienceHost: never let one out.
                        try {
                            if (auto self = weak.lock()) {
                                // Back at the bottom: stays there again. (Only
                                // the user scrolling up lets go: this also
                                // runs as the list grows, a moment before it's
                                // put back at the bottom.)
                                if (auto sv = self->m_scrollViewer.get();
                                    sv && sv.VerticalOffset() >=
                                              sv.ScrollableHeight() - 2) {
                                    self->m_wasAtBottom = true;
                                }
                                self->UpdateNewerPill();
                                self->UpdateScrollMode();
                                self->UpdateTopFade();
                            }
                        } catch (...) {
                        }
                    });
                return sv;
            }
            int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
            for (int i = count - 1; i >= 0; i--) {
                stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
            }
        }
        return nullptr;
    }

    void UpdateNewerPill() {
        auto list = m_list.get();
        auto sv = ListScrollViewer();
        if (!list || !sv) {
            return;
        }
        int newer = 0;
        if (!m_hidden && sv.VerticalOffset() < sv.ScrollableHeight() - 8) {
            if (auto panel = list.ItemsPanelRoot()) {
                double viewport = sv.ViewportHeight();
                for (auto child : panel.Children()) {
                    if (list.IndexFromContainer(child) < 0) {
                        continue;
                    }
                    auto fe = child.try_as<wux::FrameworkElement>();
                    if (!fe || fe.ActualHeight() <= 0) {
                        continue;
                    }
                    try {
                        double y =
                            fe.TransformToVisual(sv).TransformPoint({0, 0}).Y;
                        if (y >= viewport - 4) {
                            newer++;
                        }
                    } catch (...) {
                        // Recycled card mid-scroll; skip it.
                    }
                }
            }
        }

        auto pill = m_newerPill.get();
        if (!pill && newer > 0) {
            // Inside the "Notifications" bar, centered, with the same
            // native button look as "Clear all".
            auto panelFe = FindPanel(list);
            auto banner =
                panelFe ? ChildByName(panelFe, L"NotificationCenterTopBanner")
                        : nullptr;
            auto view = banner ? banner.try_as<wuxc::Panel>() : nullptr;
            if (!view) {
                return;
            }
            wuxc::Button button;
            button.HorizontalAlignment(wux::HorizontalAlignment::Center);
            button.VerticalAlignment(wux::VerticalAlignment::Center);
            button.Padding({10, 3, 10, 4});
            button.FontSize(12);
            wuxc::Canvas::SetZIndex(button, 20);
            if (auto grid = banner.try_as<wuxc::Grid>()) {
                int cols = (int)grid.ColumnDefinitions().Size();
                int rows = (int)grid.RowDefinitions().Size();
                wuxc::Grid::SetColumnSpan(button, std::max(1, cols));
                wuxc::Grid::SetRowSpan(button, std::max(1, rows));
            }
            std::weak_ptr<FlatList> weak = weak_from_this();
            button.Click(
                [weak](wf::IInspectable const&, wux::RoutedEventArgs const&) {
                    try {
                        if (auto self = weak.lock()) {
                            if (auto sv = self->ListScrollViewer()) {
                                sv.ChangeView(nullptr, sv.ScrollableHeight(),
                                              nullptr);
                            }
                        }
                    } catch (...) {
                    }
                });
            view.Children().Append(button);
            m_newerPill = winrt::make_weak(button);
            pill = button;
        }
        if (!pill) {
            return;
        }
        if (newer > 0) {
            pill.Content(winrt::box_value(
                winrt::hstring(std::to_wstring(newer) + L" newer \u2193")));
            pill.Visibility(wux::Visibility::Visible);

        } else {
            pill.Visibility(wux::Visibility::Collapsed);
        }
    }

    void RemoveNewerPill() {
        try {
            RemoveRails();
            for (auto& weak : m_plateLayers) {
                if (auto plating = weak.get()) {
                    if (auto layer = plating.Child().try_as<wuxc::Border>();
                        layer && layer.Tag()) {
                        plating.Child(nullptr);
                    }
                }
            }
            m_plateLayers.clear();
            for (auto& weak : m_seeFewerButtons) {
                if (auto b = weak.get()) {
                    if (auto parent = wuxm::VisualTreeHelper::GetParent(b)
                                          .try_as<wuxc::Panel>()) {
                        uint32_t index;
                        if (parent.Children().IndexOf(b, index)) {
                            parent.Children().RemoveAt(index);
                        }
                    }
                }
            }
            m_seeFewerButtons.clear();
        } catch (...) {
        }
        if (auto sv = m_scrollViewer.get()) {
            sv.ViewChanged(m_viewChangedToken);
            sv.DirectManipulationStarted(m_dmToken);
            if (m_wheelHandler) {
                sv.RemoveHandler(wux::UIElement::PointerWheelChangedEvent(),
                                 m_wheelHandler);
            }
            sv.UnregisterPropertyChangedCallback(
                wuxc::ScrollViewer::ExtentHeightProperty(), m_extentToken);
            sv.UnregisterPropertyChangedCallback(
                wuxc::ScrollViewer::ViewportHeightProperty(), m_viewportToken);
        }
        if (auto pill = m_newerPill.get()) {
            if (auto parent = wuxm::VisualTreeHelper::GetParent(pill)
                                  .try_as<wuxc::Panel>()) {
                uint32_t index;
                if (parent.Children().IndexOf(pill, index)) {
                    parent.Children().RemoveAt(index);
                }
            }
        }
    }

    // True when every card on screen has its app header laid out and its
    // images (app icons, previews) loaded, so nothing pops in after showing.
    // Whether a card is (partly) inside the list's visible area. Only those
    // are waited on before showing: the cache realizes every card, and
    // waiting for off-screen icons to decode held the panel back ~0.4 s.
    static bool OnScreen(wuxc::ListViewBase const& list,
                         wux::UIElement const& child) {
        auto fe = child.try_as<wux::FrameworkElement>();
        if (!fe) {
            return false;
        }
        try {
            auto r = fe.TransformToVisual(list).TransformBounds(
                {0, 0, (float)fe.ActualWidth(), (float)fe.ActualHeight()});
            return r.Y + r.Height > 0 && r.Y < list.ActualHeight();
        } catch (...) {
            return true;
        }
    }

    bool HeadersReady() {
        if (!HeadersLaidOut()) {
            return false;
        }
        auto list = m_list.get();
        auto panel = list ? list.ItemsPanelRoot() : nullptr;
        if (!panel) {
            return true;
        }
        for (auto child : panel.Children()) {
            if (list.IndexFromContainer(child) < 0 || !OnScreen(list, child)) {
                continue;
            }
            std::vector<wux::DependencyObject> stack{child};
            int budget = 400;
            while (!stack.empty() && budget-- > 0) {
                auto node = stack.back();
                stack.pop_back();
                if (auto image = node.try_as<wuxc::Image>()) {
                    auto bitmap =
                        image.Source().try_as<wuxm::Imaging::BitmapSource>();
                    if (bitmap && bitmap.PixelWidth() == 0 &&
                        image.Visibility() == wux::Visibility::Visible) {
                        return false;  // Still loading.
                    }
                    continue;
                }
                int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
                for (int i = count - 1; i >= 0; i--) {
                    stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
                }
            }
        }
        return true;
    }

    bool HeadersLaidOut() {
        auto list = m_list.get();
        auto panel = list ? list.ItemsPanelRoot() : nullptr;
        if (!panel) {
            return true;
        }
        for (auto child : panel.Children()) {
            if (list.IndexFromContainer(child) < 0 || !OnScreen(list, child)) {
                continue;
            }
            auto header = list.GroupHeaderContainerFromItemContainer(child)
                              .try_as<wux::FrameworkElement>();
            if (!header || header.ActualHeight() <= 0) {
                return false;
            }
        }
        return true;
    }

    void QueueScrollToNewest() {
        auto list = m_list.get();
        if (!list) {
            return;
        }
        std::weak_ptr<FlatList> weak = weak_from_this();
        list.Dispatcher().RunAsync(wuc::CoreDispatcherPriority::Low, [weak]() {
            auto self = weak.lock();
            auto list = self ? self->m_list.get() : nullptr;
            if (list && self->m_flat.Size() > 0) {
                try {
                    // With the panel showing: never right after a stack opened
                    // or closed, and only if the view is already at the bottom
                    // (otherwise the "newer" button says there's more).
                    if (!self->m_hidden && !self->m_settling) {
                        if (GetTickCount64() < self->m_holdScrollUntil) {
                            return;
                        }
                        auto sv = self->ListScrollViewer();
                        if (sv &&
                            sv.VerticalOffset() < sv.ScrollableHeight() - 2) {
                            return;
                        }
                    }
                    list.ScrollIntoView(
                        self->m_flat.GetAt(self->m_flat.Size() - 1));
                } catch (...) {
                }
            }
        });
    }

    void QueueScan() {
        if (m_scanQueued) {
            return;
        }
        auto list = m_list.get();
        if (!list) {
            return;
        }
        m_scanQueued = true;
        std::weak_ptr<FlatList> weak = weak_from_this();
        list.Dispatcher().RunAsync(wuc::CoreDispatcherPriority::Low, [weak]() {
            if (auto self = weak.lock()) {
                try {
                    self->Scan();
                } catch (...) {
                    Wh_Log(L"Scan error %08X", winrt::to_hresult());
                }
            }
        });
    }

    // One pass over the cards on screen: styles new ones, reads their time
    // labels, and keeps the panel's own layout in shape.
    void Scan() {
        m_scanQueued = false;
        auto list = m_list.get();
        if (!list || !m_source) {
            return;
        }

        bool changed = false;
        bool pending = false;
        bool anyCardChanged = false;
        std::vector<std::pair<void*, wuxc::TextBlock>> labels;

        // Few notifications: sit at the bottom, next to the header row and
        // calendar, instead of at the top with a gap below.
        if (list.VerticalAlignment() != wux::VerticalAlignment::Bottom) {
            list.VerticalAlignment(wux::VerticalAlignment::Bottom);
            Remember(list, kAlign);
        }

        // Cards as wide as the calendar: let the list reach past its area
        // by the cards' inset from the panel's edges (the calendar spans the
        // panel). Only the list changes, so the panel's own layout (and the
        // header row) is left alone.
        if (!m_widened && t_cardLeft > 0.5 && t_cardLeft < 40 &&
            t_cardRight >= 0 && t_cardRight < 40) {
            auto m = list.Margin();
            m_viewMargin = m;
            m_widenedView = winrt::make_weak(list.as<wux::FrameworkElement>());
            list.Margin(
                {m.Left - t_cardLeft, m.Top, m.Right - t_cardRight, m.Bottom});
            Wh_Log(L"Cards widened by %.0f/%.0f", t_cardLeft, t_cardRight);
            Wh_SetIntValue(L"insetLeft", (int)std::lround(t_cardLeft * 100));
            Wh_SetIntValue(L"insetRight", (int)std::lround(t_cardRight * 100));
            m_widened = true;
            t_cardLeft = t_cardRight = 0;
            m_containerState.clear();  // Re-style at the new width.
            pending = true;
        }

        // Scrolling up stops when the oldest card is the last one showing
        // (resting just above the bar): space above the list lets it come
        // all the way down, and no further.
        // Space above the cards: the list's height on screen minus the
        // oldest card, so a single card rests on the bar and scrolling up
        // stops with the oldest card resting there. The list's height on
        // screen is fixed by where it ends (at the bar) and where it may
        // start (the panel's top); both are independent of
        // how many cards there are. (Measuring the list's own area instead
        // was circular: that area is sized by the cards and this space.)
        {
            double viewport = 0;
            if (auto panel = FindPanel(list)) {
                // From the panel's top (it always fills the screen's height)
                // to the "Notifications" bar under the list. Both are fixed;
                // the list's own bottom isn't: Windows sometimes puts the
                // list at the top, sized by its cards, and measuring from
                // its bottom then kept a lone card stuck up there.
                auto toWindow = [](wux::UIElement const& e, float y) {
                    return e.TransformToVisual(nullptr)
                        .TransformPoint({0, y})
                        .Y;
                };
                double top = toWindow(panel, 0);
                double bottom = 0;
                auto bar = ChildByName(panel, L"NotificationCenterTopBanner");
                if (bar && bar.ActualHeight() > 0 &&
                    toWindow(bar, 0) > toWindow(list, 0)) {
                    bottom = toWindow(bar, 0);
                } else if (list.ActualHeight() > 0) {
                    bottom = toWindow(list, (float)list.ActualHeight());
                }
                viewport = bottom - top;
            }
            if (viewport > 0 && m_flat.Size() > 0) {
                // The oldest card's height, kept from when it was last built
                // (Windows drops it once it scrolls far out of view).
                void* oldestId = Identity(m_flat.GetAt(0));
                if (oldestId != m_oldestId) {
                    m_oldestId = oldestId;
                    m_oldestHeight = 0;
                }
                if (auto c = list.ContainerFromIndex(0)
                                 .try_as<wux::FrameworkElement>();
                    c && c.ActualHeight() > 0) {
                    auto m = c.Margin();
                    double h0 = c.ActualHeight() + m.Top + m.Bottom;
                    if (auto h = list.GroupHeaderContainerFromItemContainer(c)
                                     .try_as<wux::FrameworkElement>()) {
                        h0 += h.ActualHeight();
                    }
                    m_oldestHeight = h0;
                }
                double oldest = m_oldestHeight > 0 ? m_oldestHeight : 120;
                auto pad = list.Padding();
                double top = std::max(0.0, viewport - oldest - pad.Bottom);
                if (std::abs(pad.Top - top) > 2) {
                    auto sv = ListScrollViewer();
                    bool atBottom =
                        !sv || sv.VerticalOffset() >= sv.ScrollableHeight() - 2;
                    bool holding = GetTickCount64() < m_holdScrollUntil;
                    double offset = sv ? sv.VerticalOffset() : 0;
                    list.Padding({pad.Left, top, pad.Right, pad.Bottom});
                    Remember(list, kPad);
                    if (sv && atBottom && !holding) {
                        list.UpdateLayout();
                        sv.ChangeView(nullptr, sv.ScrollableHeight(), nullptr,
                                      true);
                    } else if (sv) {
                        // Scrolled up (or a stack just opened/closed, e.g.
                        // the oldest one, which changes this space): scroll
                        // by the same amount, so nothing on screen moves.
                        list.UpdateLayout();
                        double y = std::clamp(offset + (top - pad.Top), 0.0,
                                              sv.ScrollableHeight());
                        sv.ChangeView(nullptr, y, nullptr, true);
                        list.UpdateLayout();
                    }
                    anyCardChanged = true;  // Don't show until settled.
                    QueueScan();            // Measure again once laid out.
                }
            }
        }

        UpdateNewerPill();

        // No add/move animations: cards appear in place, no pop-in.
        if (!m_transitionsCleared) {
            m_transitionsCleared = true;
            m_origTransitions = list.ItemContainerTransitions();
            list.ItemContainerTransitions(
                wuxm::Animation::TransitionCollection());
        }

        // No scroll bar (scrolling still works).
        if (wuxc::ScrollViewer::GetVerticalScrollBarVisibility(list) !=
            wuxc::ScrollBarVisibility::Hidden) {
            wuxc::ScrollViewer::SetVerticalScrollBarVisibility(
                list, wuxc::ScrollBarVisibility::Hidden);
            Remember(list, kAlign);
        }

        if (auto panel = list.ItemsPanelRoot()) {
            if (auto stack = panel.try_as<wuxc::ItemsStackPanel>()) {
                UpdateScrollMode();
            }
            // Windows scrolls a stack it opens or closes into view (smoothly,
            // over a second or more): that's what dragged the view away from
            // the card you clicked. The mod does all the list's scrolling.
            if (!m_bringIntoViewHooked) {
                m_bringIntoViewHooked = true;
                panel.BringIntoViewRequested(
                    [](wux::UIElement const&,
                       wux::BringIntoViewRequestedEventArgs const& e) {
                        e.Handled(true);
                    });
            }
            for (auto child : panel.Children()) {
                if (list.IndexFromContainer(child) < 0) {
                    continue;  // Recycled container.
                }
                auto item = list.ItemFromContainer(child);
                void* id = Identity(item);

                // Cards already finished for this notification (styled, time
                // read) are skipped below; re-checking every card was slow.
                PinIconDecodeSizes(child);
                if (auto fe = child.try_as<wux::FrameworkElement>()) {
                    SlideInIfNew(fe, id);
                    PlayFlip(fe, id);
                }

                // Gap below each card and the indent of a stack's later
                // cards, every pass, for every card: Windows resets margins
                // when a stack opens or closes and reuses cards for other
                // notifications, which left some indented and some not.
                // Its negative (collapsed stack) margins are left alone.
                if (auto fe = child.try_as<wux::FrameworkElement>()) {
                    try {
                        ClassifyCard(fe, id);
                    } catch (...) {
                    }
                    auto m = fe.Margin();
                    double gap = g_settings.gap;
                    if (m.Top >= 0 && m.Bottom >= 0 &&
                        (m.Left != 0 || m.Top != 0 || m.Bottom != gap)) {
                        fe.Margin({0, 0, m.Right, gap});
                        Remember(fe, kMargin);
                    }
                    try {
                        UpdateSeeFewer(fe, id);
                    } catch (...) {
                        if (!m_loggedSeeFewer) {
                            m_loggedSeeFewer = true;
                            Wh_Log(L"See fewer error %08X",
                                   winrt::to_hresult());
                        }
                    }
                    if (IndentCard(fe, IsNested(id) ? kNestIndent : 0)) {
                        // Restyle it: its clip (cut at the card's edges) was
                        // made for the old indent, and cut the card's left
                        // edge off once the indent went away.
                        fe.UpdateLayout();  // So the clip reads the new layout.
                        m_containerState.erase(Identity(child));
                        pending = true;
                    }
                }

                void* cid = Identity(child);
                auto& done = m_containerState[cid];
                if (done.item != id) {
                    done = {id, 0, false};
                }
                if (done.finished) {
                    continue;
                }
                done.passes++;
                bool cardChanged = false;

                m_imagePending = false;
                if (StyleCard(list, child)) {
                    pending = true;  // Re-check after layout.
                    cardChanged = true;
                }
                bool waitingForImage = m_imagePending && done.passes < 10;

                auto it = m_info.find(id);
                if (it == m_info.end()) {
                    continue;
                }
                auto& info = it->second;
                TimeLabel label = ReadTimeLabel(child);
                for (auto& tb : label.all) {
                    labels.push_back({id, tb});
                }
                if (!info.known) {
                    if (label.ticks) {
                        info.known = true;
                        changed |= info.ticks != label.ticks;
                        info.ticks = label.ticks;
                    } else {
                        pending = true;  // Text may not be bound yet.
                    }
                }

                // Finished: nothing changed this pass and the time is read
                // (or the card has none, e.g. "Windows Security").
                anyCardChanged |= cardChanged;
                if (!cardChanged && !waitingForImage &&
                    (info.known || done.passes >= 3)) {
                    done.finished = true;
                }
            }
        }

        // Show the exact time, with month/day when it's not today.
        for (auto& [id, tb] : labels) {
            auto it = m_info.find(id);
            if (it == m_info.end() || !it->second.ticks) {
                continue;
            }
            auto& info = it->second;
            bool withTime = !IsDayOnly(info.ticks);
            std::wstring text = FormatTime(info.ticks, withTime);
            if (!text.empty() && std::wstring_view(tb.Text()) != text) {
                void* tbId = Identity(tb);
                if (!m_originalTexts.contains(tbId)) {
                    m_originalTexts.insert_or_assign(
                        tbId, std::make_pair(winrt::make_weak(tb), tb.Text()));
                }
                tb.Text(text);
            }
        }

        // After the cards (which find the calendar's brush first).
        MakePanelTransparent(list);  // Windows may restore it on open.
        ApplyPanelExtras(list);

        // Forget items which are gone (done here, not on removal, so items
        // Windows moves by removing and re-inserting keep their time).
        std::unordered_set<void*> present;
        for (auto& item : SourceItems()) {
            present.insert(Identity(item));
        }
        std::erase_if(m_info, [&](auto const& kv) {
            return !present.contains(kv.first);
        });

        UpdateTopFade();

        if (m_settling) {
            ShowIfSettled(changed || anyCardChanged || m_resortQueued);
        } else {
            RevealIfReady(changed || m_resortQueued);
        }

        if (pending && m_retries < 20) {
            m_retries++;
            QueueScan();
        } else if (!pending) {
            m_retries = 0;
        }
    }

    winrt::weak_ref<wuxc::ListViewBase> m_list;
    wuxd::ICollectionView m_source{nullptr};
    wfc::IObservableVector<wf::IInspectable> m_flat =
        winrt::single_threaded_observable_vector<wf::IInspectable>();
    wfc::IObservableVector<wf::IInspectable> m_groups =
        winrt::single_threaded_observable_vector<wf::IInspectable>();
    winrt::com_ptr<FlatView> m_viewImpl =
        winrt::make_self<FlatView>(m_flat, m_groups);
    wuxd::ICollectionView m_view = m_viewImpl.as<wuxd::ICollectionView>();
    bool m_resortQueued = false;
    std::unordered_map<void*,
                       std::pair<winrt::weak_ref<wux::FrameworkElement>, int>>
        m_styled;
    std::unordered_map<
        void*,
        std::pair<winrt::weak_ref<wuxc::TextBlock>, winrt::hstring>>
        m_originalTexts;
    wuxm::Brush m_fallbackBubble{nullptr};
    winrt::weak_ref<wux::FrameworkElement> m_calendarGrid;
    winrt::weak_ref<wux::FrameworkElement> m_calendarBody;
    bool m_calendarSearched = false;
    wuxm::Brush m_blendBase{nullptr};
    wuxm::Brush m_blendOverlay{nullptr};
    wuxm::Brush m_blendResult{nullptr};
    bool m_haveNativeShape = false;
    bool m_outlineLogged = false;
    bool m_hidden = false;
    bool m_wasAtBottom = true;  // The view was at the bottom, last it moved.
    std::vector<winrt::weak_ref<wux::UIElement>> m_fadeTargets;  // Faded.
    std::unordered_map<void*, std::pair<float, float>>
        m_fadeBase;  // Top, length.
    wucomp::CompositionPropertySet m_scrollProps{nullptr};
    wux::DispatcherTimer m_revealTimer{nullptr};
    void* m_oldestId = nullptr;  // The oldest card, and its last height.
    double m_oldestHeight = 0;
    bool m_deferAttach = false;
    bool m_widened = false;
    bool m_transitionsCleared = false;
    winrt::weak_ref<wuxc::ScrollViewer> m_scrollViewer;
    winrt::event_token m_viewChangedToken{};
    int64_t m_extentToken = 0;
    winrt::event_token m_dmToken{};
    wf::IInspectable m_wheelHandler{nullptr};
    int64_t m_viewportToken = 0;
    winrt::weak_ref<wuxc::Button> m_newerPill;
    wuxm::Animation::TransitionCollection m_origTransitions{nullptr};
    wux::Thickness m_viewMargin{};
    winrt::weak_ref<wux::FrameworkElement> m_widenedView;
    bool m_imagePending = false;
    std::unordered_set<void*> m_watchedImages;
    std::unordered_set<void*> m_fittedImages;
    std::unordered_map<void*, wf::IInspectable> m_groupedOf;
    std::unordered_set<void*> m_firstInGroup;
    // Open stacks: first card -> last card, and the last cards.
    std::unordered_map<void*, wf::IInspectable> m_expandedParent;
    std::unordered_set<void*> m_expandedLast;
    std::unordered_map<void*, size_t> m_carousel;  // Open stack -> card shown.
    struct CarouselInfo {
        void* group;
        size_t idx, count;
    };
    std::unordered_map<void*, CarouselInfo>
        m_carouselOf;                 // Card shown -> its place.
    void* m_collapseGroup = nullptr;  // Closing once its last card is built.
    void* m_flipGroup = nullptr;      // Stack whose card an arrow changed.
    int m_flipStep = 0;
    double m_flipTop = NAN;
    wf::IInspectable m_dismissing{nullptr};  // Card being dismissed.
    winrt::weak_ref<wux::FrameworkElement> m_dismissingItem;  // Its list item.
    std::unordered_set<void*> m_autoOpened;  // Stacks opened this opening.
    std::unordered_set<void*> m_stackOpen;   // App groups with an open stack.
    // Each app group's first card and card count, from the last build.
    std::unordered_map<void*, std::pair<void*, size_t>> m_groupShape;
    struct Candidate {
        void* group;
        void* first;
        wf::IInspectable last;
    };
    // Last cards of groups with several cards (maybe an open stack).
    std::unordered_map<void*, Candidate> m_candidateLast;
    std::unordered_map<void*, void*> m_groupOfItem;  // Card -> app group.
    std::unordered_set<void*> m_classified;    // Cards told apart (by item).
    std::unordered_set<void*> m_subgroupRows;  // Sub-group title rows.
    uint32_t m_leftOut = 0;  // Windows' items we don't show (those rows).
    std::unordered_set<void*> m_hiddenSeeMore;  // Windows' buttons we hid.
    std::vector<winrt::weak_ref<wux::FrameworkElement>> m_hiddenSeeMoreRefs;
    std::vector<winrt::weak_ref<wux::FrameworkElement>>
        m_seeFewerButtons;  // Ours.
    bool m_loggedSeeFewer = false;
    wux::Thickness m_seeFewerMargin{16, 0, 0, 12};
    std::unordered_set<void*> m_sizeHooked;  // Card grids watched for growth.
    struct ButtonLook {
        bool known = false;
        wux::Thickness padding{};
        double fontSize = 0;
        double height = 0;
        wux::CornerRadius radius{};
        wux::Thickness border{};
        wuxm::Brush background{nullptr};
        wuxm::Brush borderBrush{nullptr};
        wuxm::Brush foreground{nullptr};
    };
    ButtonLook m_seeFewerLook;
    winrt::hstring m_seeFewerText = L"See fewer";
    wuxm::Brush m_calendarOverlay{nullptr};
    std::vector<winrt::weak_ref<wuxc::Border>> m_rails;
    std::unordered_set<void*> m_cornerHooked;
    std::vector<winrt::weak_ref<wuxc::Border>> m_plateLayers;
    std::unordered_set<void*> m_slideIn;
    uint64_t m_holdScrollUntil = 0;
    std::unordered_set<void*> m_pressHooked;
    std::unordered_set<void*> m_pinnedBitmaps;
    std::vector<wuxm::Imaging::BitmapImage> m_pinnedRefs;  // Keeps ids valid.
    bool m_settling = false;
    int m_settleQuiet = 0;
    ULONGLONG m_settleStart = 0;
    ULONGLONG m_hiddenAt = 0;
    int m_quietScans = 0;
    bool m_wasEmpty = true;
    ULONGLONG m_emptySince = 0;
    // A stack opening/closing: its newest card is held in place.
    wf::IInspectable m_anchorItem{nullptr};
    double m_anchorTop = 0;
    ULONGLONG m_anchorUntil = 0;
    winrt::event_token m_anchorFrameToken{};
    bool m_anchorWheelHooked = false;
    bool m_bringIntoViewHooked = false;
    struct ContainerState {
        void* item = nullptr;
        int passes = 0;
        bool finished = false;
    };
    std::unordered_map<void*, ContainerState> m_containerState;
    double m_radius = 0;
    wux::Thickness m_thickness{};
    wuxm::Brush m_nativeBorder{nullptr};
    winrt::event_token m_loadedToken{};
    winrt::event_token m_sizeChangedToken{};
    winrt::weak_ref<wux::FrameworkElement> m_area;
    std::unordered_map<void*, ItemInfo> m_info;
    winrt::event_token m_sourceChangedToken{};
    winrt::event_token m_containerChangingToken{};
    int64_t m_itemsSourceToken = 0;
    bool m_settingSource = false;
    bool m_scanQueued = false;
    int m_retries = 0;
};

thread_local std::vector<std::shared_ptr<FlatList>> t_flatLists;

struct ClearedBackground {
    winrt::weak_ref<wux::FrameworkElement> element;
    wux::DependencyProperty property{nullptr};
};
thread_local std::vector<ClearedBackground> t_clearedBackgrounds;
thread_local std::vector<std::pair<wuxm::Brush, double>> t_fadedBrushes;

wux::DependencyProperty BackgroundPropertyOf(wux::FrameworkElement const& e) {
    if (e.try_as<wuxc::Control>())
        return wuxc::Control::BackgroundProperty();
    if (e.try_as<wuxc::Panel>())
        return wuxc::Panel::BackgroundProperty();
    if (e.try_as<wuxc::Border>())
        return wuxc::Border::BackgroundProperty();
    if (e.try_as<wuxc::ContentPresenter>())
        return wuxc::ContentPresenter::BackgroundProperty();
    if (e.try_as<winrt::Windows::UI::Xaml::Shapes::Shape>())
        return winrt::Windows::UI::Xaml::Shapes::Shape::FillProperty();
    return nullptr;
}

void ClearBackground(wux::FrameworkElement const& e) {
    auto dp = BackgroundPropertyOf(e);
    if (!dp) {
        return;
    }
    auto brush = e.GetValue(dp).try_as<wuxm::Brush>();
    if (!IsVisibleBrush(brush)) {
        return;
    }
    e.SetValue(
        dp, wuxm::SolidColorBrush(winrt::Windows::UI::Colors::Transparent()));

    // An animation (e.g. the panel opening) can hold the brush and win over
    // our value. Then fade that brush itself, unless the calendar uses it.
    auto now = e.GetValue(dp).try_as<wuxm::Brush>();
    if (IsVisibleBrush(now)) {
        if (t_calendarBrush && now == t_calendarBrush) {
            Wh_Log(L"Background held by an animation, shared with calendar");
        } else {
            t_fadedBrushes.push_back({now, now.Opacity()});
            now.Opacity(0);
            Wh_Log(L"Background held by an animation, faded its brush: %s #%s",
                   winrt::get_class_name(e).c_str(), e.Name().c_str());
        }
    }

    bool known = false;
    for (auto& c : t_clearedBackgrounds) {
        if (auto x = c.element.get(); x && x == e) {
            known = true;
        }
    }
    if (known) {
        return;  // Windows set it again (e.g. when the panel opened).
    }
    t_clearedBackgrounds.push_back({winrt::make_weak(e), dp});
    // Keep the panel's acrylic for the cards (prefer an acrylic brush).
    bool acrylic = (bool)brush.try_as<wuxm::AcrylicBrush>();
    if (!t_panelBrush ||
        (acrylic && !t_panelBrush.try_as<wuxm::AcrylicBrush>())) {
        t_panelBrush = brush;
    }
    Wh_Log(L"Cleared background: %s #%s", winrt::get_class_name(e).c_str(),
           e.Name().c_str());
}

// Clears every background between the list and the notification panel
// (Grid#NotificationCenterGrid), plus plain background layers inside the
// panel. The calendar is a separate panel and isn't touched.
struct ClearedBorder {
    winrt::weak_ref<wux::FrameworkElement> element;
    wux::DependencyProperty property{nullptr};
};
thread_local std::vector<ClearedBorder> t_clearedBorders;

wux::DependencyProperty BorderThicknessPropertyOf(
    wux::FrameworkElement const& e) {
    if (e.try_as<wuxc::Control>())
        return wuxc::Control::BorderThicknessProperty();
    if (e.try_as<wuxc::Grid>())
        return wuxc::Grid::BorderThicknessProperty();
    if (e.try_as<wuxc::Border>())
        return wuxc::Border::BorderThicknessProperty();
    if (e.try_as<wuxc::ContentPresenter>())
        return wuxc::ContentPresenter::BorderThicknessProperty();
    if (e.try_as<wuxc::StackPanel>())
        return wuxc::StackPanel::BorderThicknessProperty();
    return nullptr;
}

void ClearBorder(wux::FrameworkElement const& e) {
    auto dp = BorderThicknessPropertyOf(e);
    if (!dp) {
        return;
    }
    auto t = winrt::unbox_value_or<wux::Thickness>(e.GetValue(dp), {});
    if (t.Left == 0 && t.Top == 0 && t.Right == 0 && t.Bottom == 0) {
        return;
    }
    e.SetValue(dp, winrt::box_value(wux::Thickness{0, 0, 0, 0}));
    for (auto& c : t_clearedBorders) {
        if (auto x = c.element.get(); x && x == e) {
            return;
        }
    }
    t_clearedBorders.push_back({winrt::make_weak(e), dp});
    Wh_Log(L"Cleared border: %s #%s", winrt::get_class_name(e).c_str(),
           e.Name().c_str());
}

// Layers drawing the panel's look (background or outline) that aren't
// between the list and the panel: anything panel-sized inside the panel
// (outside the list and not a control like "Clear all"), and wrappers around
// the panel of the same size.
void ClearPanelLayers(wux::FrameworkElement const& panel,
                      wuxc::ListViewBase const& list) {
    double w = panel.ActualWidth(), h = panel.ActualHeight();
    if (w <= 0 || h <= 0) {
        return;
    }
    auto isLayer = [&](wux::FrameworkElement const& fe) {
        return !fe.try_as<wuxc::Primitives::ButtonBase>() &&
               fe.ActualWidth() >= w * 0.9 && fe.ActualHeight() >= h * 0.5;
    };

    std::vector<std::pair<wux::DependencyObject, int>> stack{{panel, 0}};
    while (!stack.empty()) {
        auto [node, depth] = stack.back();
        stack.pop_back();
        if (node == list) {
            continue;
        }
        auto fe = node.try_as<wux::FrameworkElement>();
        if (fe && fe != panel && isLayer(fe)) {
            ClearBackground(fe);
            ClearBorder(fe);
        }
        if (depth >= 4) {
            continue;
        }
        int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
        for (int i = 0; i < count; i++) {
            stack.push_back(
                {wuxm::VisualTreeHelper::GetChild(node, i), depth + 1});
        }
    }

    wux::DependencyObject up = panel;
    for (int i = 0; i < 3; i++) {
        up = wuxm::VisualTreeHelper::GetParent(up);
        auto fe = up ? up.try_as<wux::FrameworkElement>() : nullptr;
        if (!fe || std::abs(fe.ActualWidth() - w) > 4 ||
            std::abs(fe.ActualHeight() - h) > 4) {
            break;
        }
        ClearBackground(fe);
        ClearBorder(fe);
    }
}

// The notification panel (Grid#NotificationCenterGrid) above the list.
wux::FrameworkElement FindPanel(wux::DependencyObject const& list) {
    wux::DependencyObject up = list;
    for (int i = 0; i < 30 && up; i++) {
        up = wuxm::VisualTreeHelper::GetParent(up);
        auto fe = up ? up.try_as<wux::FrameworkElement>() : nullptr;
        if (fe && fe.Name() == L"NotificationCenterGrid") {
            return fe;
        }
    }
    return nullptr;
}

struct PanelExtras {
    winrt::weak_ref<wux::FrameworkElement> panel;
    wux::Media::Shadow shadow{nullptr};
    winrt::Windows::Foundation::Numerics::float3 translation{};
    bool shadowCleared = false;
    bool sized = false;
    // "Notifications / Clear all" row moved to the bottom.
    bool moved = false;
    int rowA = -1, rowB = -1;
    wux::GridLength heightA{}, heightB{};
    std::vector<std::pair<winrt::weak_ref<wux::FrameworkElement>, int>> rows;
    winrt::weak_ref<wux::FrameworkElement> banner;
    winrt::weak_ref<wux::FrameworkElement> view;
    winrt::weak_ref<wux::FrameworkElement> list;
    bool listPadSaved = false;
    wux::Thickness listPad{};
    // Our bubble behind a bare "No new notifications" text.
    winrt::weak_ref<wuxc::Border> emptyBubble;
    winrt::weak_ref<wuxc::TextBlock> emptyText;
    winrt::weak_ref<wuxc::TextBlock> title;
    std::wstring titleText;
    double titleInset = 0;
    winrt::weak_ref<wuxc::Button> gear;
    winrt::weak_ref<wux::FrameworkElement> dndText;
    winrt::weak_ref<wux::FrameworkElement> dndBlock;
    uint64_t lastSearch = 0;
    winrt::weak_ref<wuxc::Primitives::ToggleButton> dndToggle;
    winrt::event_token layoutToken{};
    winrt::weak_ref<wux::FrameworkElement> layoutPanel;
    double barTop = NAN;  // The bar's top in the window, last layout.
    // Windows' own values of everything changed on its elements, put back
    // exactly as they were (clearing them instead wiped values Windows set
    // in its markup, so the bar came back wrong after a settings change).
    struct Saved {
        winrt::weak_ref<wux::DependencyObject> obj;
        wux::DependencyProperty dp{nullptr};
        wf::IInspectable value{nullptr};
    };
    std::vector<Saved> saved;
    // Calendar events.
    winrt::weak_ref<wuxc::CalendarView> calView;
    winrt::event_token dayToken{};
    winrt::event_token calLayoutToken{};
    uint64_t lastPaint = 0;
    wf::IInspectable tapHandler{nullptr};
    winrt::weak_ref<wuxc::Flyout> flyout;
    uint64_t calSearch = 0;
};

void Keep(PanelExtras& extras,
          wux::DependencyObject const& obj,
          wux::DependencyProperty const& dp) {
    for (auto& s : extras.saved) {
        if (s.dp == dp && s.obj.get() == obj) {
            return;
        }
    }
    extras.saved.push_back({winrt::make_weak(obj), dp, obj.ReadLocalValue(dp)});
}

void KeepLook(PanelExtras& extras, wux::FrameworkElement const& e) {
    if (e.try_as<wuxc::Control>()) {
        Keep(extras, e, wuxc::Control::BackgroundProperty());
        Keep(extras, e, wuxc::Control::BorderBrushProperty());
        Keep(extras, e, wuxc::Control::BorderThicknessProperty());
        Keep(extras, e, wuxc::Control::CornerRadiusProperty());
    } else if (e.try_as<wuxc::Grid>()) {
        Keep(extras, e, wuxc::Panel::BackgroundProperty());
        Keep(extras, e, wuxc::Grid::BorderBrushProperty());
        Keep(extras, e, wuxc::Grid::BorderThicknessProperty());
        Keep(extras, e, wuxc::Grid::CornerRadiusProperty());
    } else if (e.try_as<wuxc::Border>()) {
        Keep(extras, e, wuxc::Border::BackgroundProperty());
        Keep(extras, e, wuxc::Border::BorderBrushProperty());
        Keep(extras, e, wuxc::Border::BorderThicknessProperty());
        Keep(extras, e, wuxc::Border::CornerRadiusProperty());
    } else if (e.try_as<wuxc::StackPanel>()) {
        Keep(extras, e, wuxc::Panel::BackgroundProperty());
        Keep(extras, e, wuxc::StackPanel::BorderBrushProperty());
        Keep(extras, e, wuxc::StackPanel::BorderThicknessProperty());
        Keep(extras, e, wuxc::StackPanel::CornerRadiusProperty());
    }
}

void PutBack(PanelExtras& extras) {
    for (auto it = extras.saved.rbegin(); it != extras.saved.rend(); ++it) {
        try {
            auto obj = it->obj.get();
            if (!obj) {
                continue;
            }
            if (!it->value ||
                it->value == wux::DependencyProperty::UnsetValue()) {
                obj.ClearValue(it->dp);
            } else {
                obj.SetValue(it->dp, it->value);
            }
        } catch (...) {
        }
    }
    extras.saved.clear();
}

wux::FrameworkElement ChildByName(wux::FrameworkElement const& parent,
                                  std::wstring_view name) {
    int count = wuxm::VisualTreeHelper::GetChildrenCount(parent);
    for (int i = 0; i < count; i++) {
        auto fe = wuxm::VisualTreeHelper::GetChild(parent, i)
                      .try_as<wux::FrameworkElement>();
        if (fe && std::wstring_view(fe.Name()) == name) {
            return fe;
        }
    }
    return nullptr;
}

// True if the notification list is inside this element.
bool ContainsList(wux::FrameworkElement const& fe) {
    std::vector<wux::DependencyObject> stack{fe};
    int budget = 2000;
    while (!stack.empty() && budget-- > 0) {
        auto node = stack.back();
        stack.pop_back();
        if (node.try_as<wuxc::ListViewBase>()) {
            return true;
        }
        int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
        for (int i = count - 1; i >= 0; i--) {
            stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
        }
    }
    return false;
}

// The block holding the "Do not disturb is on" message (and its settings
// link): found by an element name mentioning Do Not Disturb, or by the
// English text, then widened to the block that holds the whole message.
// "No new notifications": the text and the outermost element around it that
// doesn't also hold the notification list.
wux::FrameworkElement FindEmptyMessage(wux::FrameworkElement const& panel,
                                       wuxc::TextBlock& text) {
    if (auto named = FindByName(panel, L"NoNotificationsTextBlock", 3000)) {
        text = named.try_as<wuxc::TextBlock>();
        if (text) {
            return nullptr;
        }
    }
    std::vector<wux::DependencyObject> stack{panel};
    wuxc::TextBlock fallback{nullptr};
    int budget = 3000;
    while (!stack.empty() && budget-- > 0 && !text) {
        auto node = stack.back();
        stack.pop_back();
        if (node.try_as<wuxc::ListViewBase>()) {
            continue;
        }
        if (auto tb = node.try_as<wuxc::TextBlock>()) {
            if (Normalize(tb.Text()).find(L"no new notifications") !=
                std::wstring::npos) {
                if (tb.ActualHeight() > 0) {
                    text = tb;  // A showing one wins.
                } else if (!fallback) {
                    fallback = tb;
                }
            }
            continue;
        }
        int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
        for (int i = count - 1; i >= 0; i--) {
            stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
        }
    }
    if (!text) {
        text = fallback;
    }
    if (!text) {
        return nullptr;
    }
    wux::FrameworkElement block{nullptr};
    wux::DependencyObject up = text;
    for (int i = 0; i < 4; i++) {
        up = wuxm::VisualTreeHelper::GetParent(up);
        auto fe = up ? up.try_as<wux::FrameworkElement>() : nullptr;
        if (!fe || fe == panel || ContainsList(fe) ||
            std::wstring_view(fe.Name()) == L"NotificationCenterView") {
            break;
        }
        if (fe.try_as<wuxc::Panel>() || fe.try_as<wuxc::Border>()) {
            block = fe;
        }
    }
    return block;
}

wux::FrameworkElement FindDndMessage(wux::FrameworkElement const& panel,
                                     wux::FrameworkElement& textOut) {
    // The text, anywhere in the panel (it can sit in the list's own header),
    // but not inside a notification.
    std::vector<wux::DependencyObject> stack{panel};
    int budget = 4000;
    wux::FrameworkElement hit{nullptr};
    while (!stack.empty() && budget-- > 0 && !hit) {
        auto node = stack.back();
        stack.pop_back();
        if (node.try_as<wuxc::Primitives::SelectorItem>() ||
            node.try_as<wuxc::ListViewHeaderItem>()) {
            continue;
        }
        auto fe = node.try_as<wux::FrameworkElement>();
        if (fe && fe.ActualHeight() <= 0) {
            continue;
        }
        if (auto tb = node.try_as<wuxc::TextBlock>()) {
            std::wstring text = Normalize(tb.Text());
            if (text.find(L"do not disturb") != std::wstring::npos ||
                text.find(L"priority notifications") != std::wstring::npos) {
                hit = fe;
                break;
            }
            continue;
        }
        int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
        for (int i = count - 1; i >= 0; i--) {
            stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
        }
    }
    if (!hit) {
        return nullptr;
    }
    textOut = hit;
    // Widen to the whole message (icon, text, settings link): the outermost
    // element that doesn't also hold notifications. Prefer the one drawing
    // the dark background, so that's what becomes the bubble.
    wux::FrameworkElement outer{nullptr};
    wux::FrameworkElement withBackground{nullptr};
    wux::DependencyObject up = hit;
    for (int i = 0; i < 8; i++) {
        up = wuxm::VisualTreeHelper::GetParent(up);
        auto fe = up ? up.try_as<wux::FrameworkElement>() : nullptr;
        if (!fe || fe == panel || fe.try_as<wuxc::ListViewBase>() ||
            fe.try_as<wuxc::ScrollViewer>() || ContainsList(fe)) {
            break;
        }
        if (fe.try_as<wuxc::Panel>() || fe.try_as<wuxc::Border>()) {
            outer = fe;
            if (auto dp = BackgroundPropertyOf(fe)) {
                if (IsVisibleBrush(fe.GetValue(dp).try_as<wuxm::Brush>())) {
                    withBackground = fe;
                }
            }
        }
    }
    return withBackground ? withBackground : outer;
}

// Swaps the header row ("Notifications / Clear all") and the list's row, so
// the header sits at the bottom, right above the calendar, and gives it the
// calendar header's look.
thread_local std::vector<PanelExtras> t_panelExtras;

// The bar's title carries the panel's status in one short line.
wux::FrameworkElement FindCalendar(wux::FrameworkElement const& panel);

// How far the calendar's date text sits from the calendar's left edge.
double CalendarTextInset(wux::FrameworkElement const& panel) {
    if (auto calendar = FindCalendar(panel)) {
        if (auto header = FindByName(calendar, L"CalendarHeader", 400)) {
            if (auto text = FindByClass(
                    header, L"Windows.UI.Xaml.Controls.TextBlock", 60)) {
                if (text.ActualWidth() > 0) {
                    double x = text.TransformToVisual(calendar)
                                   .TransformPoint({0, 0})
                                   .X;
                    if (x > 4 && x < 60) {
                        return x;
                    }
                }
            }
        }
    }
    return 20;
}

void UpdateBarTitle(wux::FrameworkElement const& panel, PanelExtras& extras) {
    auto banner = extras.banner.get();
    if (!banner) {
        return;
    }
    // "Do not disturb is on", "No new notifications" or "Notifications".
    // Windows' own messages for these are hidden (kept in the tree, so
    // Windows can still show and hide them and we can follow).
    try {
        // Title: the first text in the bar (not inside a button).
        auto title = extras.title.get();
        if (!title) {
            std::vector<wux::DependencyObject> stack{banner};
            int budget = 200;
            while (!stack.empty() && budget-- > 0 && !title) {
                auto node = stack.back();
                stack.pop_back();
                if (node.try_as<wuxc::Primitives::ButtonBase>()) {
                    continue;
                }
                if (auto tb = node.try_as<wuxc::TextBlock>()) {
                    if (!tb.Text().empty()) {
                        title = tb;
                    }
                    continue;
                }
                int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
                for (int i = count - 1; i >= 0; i--) {
                    stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
                }
            }
            if (title) {
                extras.title = winrt::make_weak(title);
                extras.titleText = title.Text();
                Keep(extras, title, wuxc::TextBlock::TextTrimmingProperty());
                Keep(extras, title, wuxc::TextBlock::TextWrappingProperty());
                Keep(extras, title, wux::FrameworkElement::MarginProperty());
                title.TextTrimming(wux::TextTrimming::CharacterEllipsis);
                title.TextWrapping(wux::TextWrapping::NoWrap);
            }
        }
        // Keep the title off the bar's left edge. (With app grouping on, the
        // bar is widened to the cards' edges but the title stayed put, so it
        // sat right against the edge.)
        if (auto banner = extras.banner.get();
            title && banner && title.ActualWidth() > 0) {
            double x = title.TransformToVisual(banner).TransformPoint({0, 0}).X;
            if (extras.titleInset <= 0) {
                extras.titleInset = CalendarTextInset(panel);  // Like the date.
            }
            const double want = extras.titleInset;
            if (std::abs(x - want) > 1) {
                auto m = title.Margin();
                m.Left = std::max(0.0, m.Left + (want - x));
                title.Margin(m);
            }
        }

        // "No new notifications".
        auto empty = extras.emptyText.get();
        bool maySearch = GetTickCount64() - extras.lastSearch > 300;
        // Windows sometimes makes the message again: look again if the one
        // we have isn't showing.
        bool emptyShown = false;
        if (empty) {
            emptyShown = empty.Visibility() == wux::Visibility::Visible &&
                         empty.ActualHeight() > 0;
        }
        if (empty && !emptyShown && maySearch) {
            empty = nullptr;
        }
        if ((!empty || !extras.dndText.get()) && maySearch) {
            extras.lastSearch = GetTickCount64();
        } else {
            maySearch = false;
        }
        if (!empty && maySearch) {
            wuxc::TextBlock found{nullptr};
            FindEmptyMessage(panel, found);
            if (found) {
                empty = found;
                extras.emptyText = winrt::make_weak(found);
            }
        }
        if (empty && empty.Opacity() != 1) {
            empty.ClearValue(wux::UIElement::OpacityProperty());
        }

        // "Do not disturb is on" (+ explanation and settings link).
        auto dndText = extras.dndText.get();
        auto dndBlock = extras.dndBlock.get();
        if (!dndText) {
            // Windows' own name for it; the text search is a fallback.
            if (auto named = ChildByName(panel, L"DoNotDisturbSubtext")) {
                dndBlock = named;
                dndText = named;
                // Its "Do not disturb is on" line, to tell on from off.
                std::vector<wux::DependencyObject> stack{named};
                int budget = 200;
                while (!stack.empty() && budget-- > 0) {
                    auto node = stack.back();
                    stack.pop_back();
                    if (auto tb = node.try_as<wuxc::TextBlock>()) {
                        if (Normalize(tb.Text()).find(L"disturb") !=
                            std::wstring::npos) {
                            dndText = tb;
                            break;
                        }
                        continue;
                    }
                    int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
                    for (int i = count - 1; i >= 0; i--) {
                        stack.push_back(
                            wuxm::VisualTreeHelper::GetChild(node, i));
                    }
                }
            } else if (maySearch) {
                wux::FrameworkElement text{nullptr};
                auto block = FindDndMessage(panel, text);
                if (text) {
                    dndText = text;
                    dndBlock = block ? block : text;
                }
            }
            if (dndText) {
                extras.dndText = winrt::make_weak(dndText);
                extras.dndBlock = winrt::make_weak(dndBlock);
            }
        }
        if (dndBlock) {
            Keep(extras, dndBlock, wux::FrameworkElement::MaxHeightProperty());
            Keep(extras, dndBlock, wux::UIElement::OpacityProperty());
            if (dndBlock.MaxHeight() != 0) {
                dndBlock.MaxHeight(0);
            }
            if (dndBlock.Opacity() != 0) {
                dndBlock.Opacity(0);
            }
        }

        // Shown = Windows has it visible (it and everything above it).
        auto visible = [&](wux::FrameworkElement const& e) {
            wux::DependencyObject node = e;
            for (int i = 0; node && i < 40; i++) {
                if (auto u = node.try_as<wux::UIElement>()) {
                    if (u.Visibility() != wux::Visibility::Visible) {
                        return false;
                    }
                }
                if (node == panel) {
                    return true;
                }
                node = wuxm::VisualTreeHelper::GetParent(node);
            }
            return node != nullptr;
        };
        bool dndOn = dndText && visible(dndText);
        if (dndOn) {
            if (auto tb = dndText.try_as<wuxc::TextBlock>()) {
                dndOn = !tb.Text().empty();
            }
        }
        // Best source: Windows' own Do not disturb toggle in the bar.
        auto toggle = extras.dndToggle.get();
        if (!toggle) {
            toggle = FindByName(banner, L"DoNotDisturbButton", 200)
                         .try_as<wuxc::Primitives::ToggleButton>();
            if (toggle) {
                extras.dndToggle = winrt::make_weak(toggle);
            }
        }
        if (toggle) {
            auto checked = toggle.IsChecked();
            dndOn = checked && checked.Value();
        }
        bool isEmpty = empty && visible(empty);

        // "No new notifications": a small centred pill right above the bar,
        // in the bar's look.
        if (empty) {
            auto parent =
                wuxm::VisualTreeHelper::GetParent(empty).try_as<wuxc::Panel>();
            auto bg = extras.emptyBubble.get();
            // The pill sits next to the bar in the panel (behind the list
            // area), not with the text inside the list area: there the
            // same brush rendered differently from the bar.
            auto panelGrid = panel.try_as<wuxc::Grid>();
            if (!bg && parent && panelGrid) {
                bg = wuxc::Border();
                bg.IsHitTestVisible(false);
                bg.VerticalAlignment(wux::VerticalAlignment::Top);
                bg.HorizontalAlignment(wux::HorizontalAlignment::Center);
                bg.Height(32);
                wuxc::Grid::SetRow(bg, 0);
                wuxc::Grid::SetRowSpan(
                    bg, std::max<int>(1, panelGrid.RowDefinitions().Size()));
                wuxc::Grid::SetColumnSpan(
                    bg, std::max<int>(1, panelGrid.ColumnDefinitions().Size()));
                panelGrid.Children().InsertAt(0, bg);
                extras.emptyBubble = winrt::make_weak(bg);
                Keep(extras, empty,
                     wux::FrameworkElement::VerticalAlignmentProperty());
                Keep(extras, empty,
                     wux::FrameworkElement::HorizontalAlignmentProperty());
                Keep(extras, empty, wux::FrameworkElement::MarginProperty());
            }
            if (bg && parent) {
                auto want = isEmpty ? wux::Visibility::Visible
                                    : wux::Visibility::Collapsed;
                if (bg.Visibility() != want) {
                    bg.Visibility(want);
                }
                // A small pill: the bar's look, fully rounded, sized to the text.
                Look barLook;
                if (GetLook(banner, barLook)) {
                    SetLook(bg, barLook.background, barLook.border,
                            barLook.thickness, {16, 16, 16, 16});
                }
                double tw = empty.ActualWidth();
                if (tw > 0 && (std::isnan(bg.Width()) ||
                               std::abs(bg.Width() - (tw + 32)) > 0.5)) {
                    bg.Width(tw + 32);
                }
                double gap = (double)g_settings.gap;
                // Same left/right edges as the bar, its bottom the gap above
                // the bar (in the panel).
                auto bpp =
                    banner.TransformToVisual(panel).TransformPoint({0, 0});
                wux::Thickness bm{
                    bpp.X, std::max(0.0, bpp.Y - gap - 32),
                    panel.ActualWidth() - (bpp.X + banner.ActualWidth()), 0};
                auto cur = bg.Margin();
                if (std::abs(cur.Left - bm.Left) > 0.5 ||
                    std::abs(cur.Right - bm.Right) > 0.5 ||
                    std::abs(cur.Top - bm.Top) > 0.5) {
                    bg.Margin(bm);
                }
                // The text's own place: the bar's edges in its parent.
                auto bp =
                    banner.TransformToVisual(parent).TransformPoint({0, 0});
                double left = bp.X;
                double right =
                    parent.ActualWidth() - (bp.X + banner.ActualWidth());
                double th = empty.ActualHeight();
                wux::Thickness tm{left, 0, right, gap + (32 - th) / 2};
                auto ct = empty.Margin();
                if (th > 0 && (std::abs(ct.Left - tm.Left) > 0.5 ||
                               std::abs(ct.Bottom - tm.Bottom) > 0.5)) {
                    empty.Margin(tm);
                }
                if (empty.HorizontalAlignment() !=
                    wux::HorizontalAlignment::Center) {
                    empty.HorizontalAlignment(wux::HorizontalAlignment::Center);
                }
                if (empty.VerticalAlignment() !=
                    wux::VerticalAlignment::Bottom) {
                    empty.VerticalAlignment(wux::VerticalAlignment::Bottom);
                }
            }
        }

        if (title) {
            winrt::hstring want = dndOn
                                      ? winrt::hstring(L"Do not disturb is on")
                                      : winrt::hstring(extras.titleText);
            if (title.Text() != want) {
                title.Text(want);
                Wh_Log(L"Bar title: %s", want.c_str());
            }
        }
        static int lastState = -1;
        int state = (empty ? 1 : 0) | (dndText ? 2 : 0) | (title ? 4 : 0);
        if (state != lastState) {
            lastState = state;
            Wh_Log(L"Bar: title %s, empty message %s, DND message %s",
                   title ? L"found" : L"missing", empty ? L"found" : L"missing",
                   dndText ? L"found" : L"missing");
        }
    } catch (...) {
        Wh_Log(L"Bar title error %08X", winrt::to_hresult());
    }
}

void MoveBanner(wux::FrameworkElement const& panel, PanelExtras& extras) {
    if (!extras.moved) {
        auto grid = panel.try_as<wuxc::Grid>();
        auto banner = ChildByName(panel, L"NotificationCenterTopBanner");
        auto view = ChildByName(panel, L"NotificationCenterView");
        if (!grid || !banner || !view) {
            return;
        }
        int a = wuxc::Grid::GetRow(banner), b = wuxc::Grid::GetRow(view);
        auto defs = grid.RowDefinitions();
        if (a == b || a >= (int)defs.Size() || b >= (int)defs.Size()) {
            Wh_Log(L"Header row: unexpected layout (%d, %d, %u rows)", a, b,
                   defs.Size());
            extras.moved = true;  // Don't retry.
            return;
        }
        extras.rowA = a;
        extras.rowB = b;
        extras.heightA = defs.GetAt(a).Height();
        extras.heightB = defs.GetAt(b).Height();
        defs.GetAt(a).Height(extras.heightB);
        defs.GetAt(b).Height(extras.heightA);
        int count = wuxm::VisualTreeHelper::GetChildrenCount(panel);
        for (int i = 0; i < count; i++) {
            auto fe = wuxm::VisualTreeHelper::GetChild(panel, i)
                          .try_as<wux::FrameworkElement>();
            if (!fe) {
                continue;
            }
            int row = wuxc::Grid::GetRow(fe);
            if (row == a || row == b) {
                extras.rows.push_back({winrt::make_weak(fe), row});
                wuxc::Grid::SetRow(fe, row == a ? b : a);
            }
        }
        extras.banner = winrt::make_weak(banner);
        // The notification area only grows to fit its cards; sit it at the
        // bottom of its space, against the header row, not at the top.
        Keep(extras, view, wux::FrameworkElement::VerticalAlignmentProperty());
        view.VerticalAlignment(wux::VerticalAlignment::Bottom);
        extras.view = winrt::make_weak(view);
        extras.moved = true;
        Wh_Log(L"Header row moved to the bottom");
    }

    auto banner = extras.banner.get();
    if (!banner) {
        return;
    }

    // The calendar's own look, read from the calendar next to the panel (so
    // it works with no notifications too).
    wuxm::Brush brush = t_calendarBrush;
    wuxm::Brush outline = t_outlineBrush;
    double r = t_outlineRadius;
    if (auto parent = wuxm::VisualTreeHelper::GetParent(panel)
                          .try_as<wux::FrameworkElement>()) {
        if (auto calendar = ChildByName(parent, L"CalendarCenterGrid")) {
            Look cal;
            GetLook(calendar, cal);
            if (IsVisibleBrush(cal.background)) {
                brush = cal.background;
            }
            if (IsVisibleBrush(cal.border)) {
                outline = cal.border;
            }
            if (cal.radius.TopLeft > 0) {
                r = cal.radius.TopLeft;
            }
        }
    }
    if (!IsVisibleBrush(brush)) {
        return;
    }

    // Same left/right edges as the cards (16 px until a card has been seen).
    double left = t_cardLeft >= 0 && t_cardLeft < 40 ? t_cardLeft : 16;
    double right = t_cardRight >= 0 && t_cardRight < 40 ? t_cardRight : 16;

    auto bubble = [&](wux::FrameworkElement const& fe, double top,
                      double bottom) {
        Look look;
        GetLook(fe, look);
        if (look.background != brush || look.border != outline) {
            KeepLook(extras, fe);
            SetLook(fe, brush, outline, {1, 1, 1, 1}, {r, r, r, r});
        }
        // Margins are relative to the element's parent, which may itself be
        // inset inside the panel (the notification area is).
        double l = left, rr = right;
        if (auto parent = wuxm::VisualTreeHelper::GetParent(fe)
                              .try_as<wux::FrameworkElement>();
            parent && parent != panel) {
            double px =
                parent.TransformToVisual(panel).TransformPoint({0, 0}).X;
            double pr = panel.ActualWidth() - (px + parent.ActualWidth());
            l = std::max(0.0, left - px);
            rr = std::max(0.0, right - pr);
        }
        auto m = fe.Margin();
        if (std::abs(m.Left - l) > 0.5 || std::abs(m.Right - rr) > 0.5 ||
            m.Top != top || m.Bottom != bottom) {
            Keep(extras, fe, wux::FrameworkElement::MarginProperty());
            fe.Margin({l, top, rr, bottom});
        }
    };

    bubble(banner, 12, 0);

    // Cards disappear into the bar: the notification area reaches down to
    // the bar's top edge (no gap), where the list cuts them off.
    if (auto view = extras.view.get(); view && banner.ActualHeight() > 0) {
        double overlap = banner.Margin().Top;  // The gap above the bar.
        Keep(extras, banner, wuxc::Canvas::ZIndexProperty());
        wuxc::Canvas::SetZIndex(banner, 10);
        auto vm = view.Margin();
        if (std::abs(vm.Bottom + overlap) > 0.5) {
            Keep(extras, view, wux::FrameworkElement::MarginProperty());
            view.Margin({vm.Left, vm.Top, vm.Right, -overlap});
        }
    }

    UpdateBarTitle(panel, extras);
    if (!extras.layoutToken) {
        winrt::weak_ref<wux::FrameworkElement> weakPanel =
            winrt::make_weak(panel);
        // Windows shows/hides its messages without touching the list (Do not
        // disturb toggled, last notification cleared): follow every layout.
        extras.layoutToken = panel.LayoutUpdated(
            [weakPanel](wf::IInspectable const&, wf::IInspectable const&) {
                try {
                    auto p = weakPanel.get();
                    if (!p) {
                        return;
                    }
                    for (auto& e : t_panelExtras) {
                        if (e.panel.get() == p) {
                            UpdateBarTitle(p, e);
                            if (auto bar = ChildByName(
                                    p, L"NotificationCenterTopBanner")) {
                                double y = bar.TransformToVisual(nullptr)
                                               .TransformPoint({0, 0})
                                               .Y;
                                if (!std::isnan(e.barTop) &&
                                    std::abs(y - e.barTop) > 0.5) {
                                    for (auto& f : t_flatLists) {
                                        f->BarMoved();
                                    }
                                }
                                e.barTop = y;
                            }
                            break;
                        }
                    }
                } catch (...) {
                }
            });
        extras.layoutPanel = weakPanel;
    }
}

void RestoreBanner(PanelExtras& extras) {
    if (auto p = extras.layoutPanel.get(); p && extras.layoutToken) {
        p.LayoutUpdated(extras.layoutToken);
    }
    extras.layoutToken = {};
    if (extras.moved && extras.rowA >= 0) {
        if (auto panel = extras.panel.get()) {
            if (auto grid = panel.try_as<wuxc::Grid>()) {
                auto defs = grid.RowDefinitions();
                if (extras.rowA < (int)defs.Size() &&
                    extras.rowB < (int)defs.Size()) {
                    defs.GetAt(extras.rowA).Height(extras.heightA);
                    defs.GetAt(extras.rowB).Height(extras.heightB);
                }
            }
        }
        for (auto& [weak, row] : extras.rows) {
            if (auto fe = weak.get()) {
                wuxc::Grid::SetRow(fe, row);
            }
        }
    }
    if (auto list = extras.list.get(); list && extras.listPadSaved) {
        if (auto lv = list.try_as<wuxc::Control>()) {
            lv.Padding(extras.listPad);
        }
    }
    if (auto bg = extras.emptyBubble.get()) {
        try {
            if (auto parent = wuxm::VisualTreeHelper::GetParent(bg)
                                  .try_as<wuxc::Panel>()) {
                uint32_t index;
                if (parent.Children().IndexOf(bg, index)) {
                    parent.Children().RemoveAt(index);
                }
            }
        } catch (...) {
        }
    }
    if (auto title = extras.title.get()) {
        title.Text(extras.titleText);
    }
    PutBack(extras);
}

// No shadow/depth (it draws the outline around the transparent panel) and an
// optional max height, so the panel doesn't grow to full screen height.

////////////////////////////////////////////////////////////////////////////////
// Settings page in the panel: a gear next to the calendar's expand/collapse
// arrow slides in a page with all of the mod's settings. Settings are kept by
// the mod (not in Windhawk) and apply when the page is closed.

void LoadSettings();
void BumpEventsRevision();
void LoadEvents();
void DeleteAllEvents();
size_t SavedEventCount();

void CleanupForCurrentThread();
void OnElementAdded(wf::IInspectable const& element, PCWSTR type);
void GuardFocusForDismiss(wux::DependencyObject const& list);

struct PanelSetting {
    const wchar_t* key;
    const wchar_t* label;
    const wchar_t* description;
    const wchar_t* glyph;
    int defaultValue;
};

const PanelSetting kPanelSettings[] = {
    {L"hideFocus", L"Hide Focus", L"Hides the Focus timer under the calendar",
     L"", 1},
    {L"carousel", L"Flip through stacks",
     L"Shows one card of a stack, with arrows to go through the rest",
     L"\uE8AB", 1},
    {L"events", L"Calendar events",
     L"Click a date to add events, with optional reminders", L"\uE787", 0},
};
constexpr int kDefaultGap = 12;

// Windows' built-in notification sounds for event reminders. (Notifications
// from apps without a package can't play sound files of their own.)
struct ReminderSound {
    const wchar_t* label;
    const wchar_t* src;  // nullptr = silent.
    bool loop;           // Plays until the reminder is dismissed.
};
const ReminderSound kSounds[] = {
    {L"Default", L"ms-winsoundevent:Notification.Default", false},
    {L"Reminder", L"ms-winsoundevent:Notification.Reminder", false},
    {L"Mail", L"ms-winsoundevent:Notification.Mail", false},
    {L"IM", L"ms-winsoundevent:Notification.IM", false},
    {L"SMS", L"ms-winsoundevent:Notification.SMS", false},
    {L"Alarm 1", L"ms-winsoundevent:Notification.Looping.Alarm", true},
    {L"Alarm 2", L"ms-winsoundevent:Notification.Looping.Alarm2", true},
    {L"Alarm 3", L"ms-winsoundevent:Notification.Looping.Alarm3", true},
    {L"Alarm 4", L"ms-winsoundevent:Notification.Looping.Alarm4", true},
    {L"Alarm 5", L"ms-winsoundevent:Notification.Looping.Alarm5", true},
    {L"Alarm 6", L"ms-winsoundevent:Notification.Looping.Alarm6", true},
    {L"Alarm 7", L"ms-winsoundevent:Notification.Looping.Alarm7", true},
    {L"Alarm 8", L"ms-winsoundevent:Notification.Looping.Alarm8", true},
    {L"Alarm 9", L"ms-winsoundevent:Notification.Looping.Alarm9", true},
    {L"Alarm 10", L"ms-winsoundevent:Notification.Looping.Alarm10", true},
    {L"Call 1", L"ms-winsoundevent:Notification.Looping.Call", true},
    {L"Call 2", L"ms-winsoundevent:Notification.Looping.Call2", true},
    {L"Call 3", L"ms-winsoundevent:Notification.Looping.Call3", true},
    {L"Call 4", L"ms-winsoundevent:Notification.Looping.Call4", true},
    {L"Call 5", L"ms-winsoundevent:Notification.Looping.Call5", true},
    {L"Call 6", L"ms-winsoundevent:Notification.Looping.Call6", true},
    {L"Call 7", L"ms-winsoundevent:Notification.Looping.Call7", true},
    {L"Call 8", L"ms-winsoundevent:Notification.Looping.Call8", true},
    {L"Call 9", L"ms-winsoundevent:Notification.Looping.Call9", true},
    {L"Call 10", L"ms-winsoundevent:Notification.Looping.Call10", true},
    {L"Silent", nullptr, false},
};
constexpr int kSoundCount = ARRAYSIZE(kSounds);

// Plays a sound once, as a preview (looping ones too). The sound events are
// Windows' own (Sound settings), looked up by name.
void PreviewSound(int index) {
    auto& snd = kSounds[std::clamp(index, 0, kSoundCount - 1)];
    if (!snd.src) {
        PlaySoundW(nullptr, nullptr, 0);  // Silent: stop any preview.
        return;
    }
    const wchar_t* name = wcschr(snd.src, L':');
    name = name ? name + 1 : snd.src;
    if (PlaySoundW(name, nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT)) {
        return;
    }
    // Not found as a name: its file, from the sound scheme.
    std::wstring key = std::wstring(L"AppEvents\\Schemes\\Apps\\.Default\\") +
                       name + L"\\.Current";
    WCHAR file[MAX_PATH] = L"", expanded[MAX_PATH] = L"";
    DWORD size = sizeof(file);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr,
                     RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                     nullptr, file, &size) == ERROR_SUCCESS &&
        ExpandEnvironmentStringsW(file, expanded, ARRAYSIZE(expanded)) &&
        *expanded) {
        if (!PlaySoundW(expanded, nullptr,
                        SND_FILENAME | SND_ASYNC | SND_NODEFAULT)) {
            Wh_Log(L"Sound preview: can't play %s", expanded);
        }
    } else {
        Wh_Log(L"Sound preview: %s not found", name);
    }
}

std::wstring SettingKey(const wchar_t* key) {
    return std::wstring(L"s_") + key;
}

int DefaultSetting(const wchar_t* key) {
    for (auto& ps : kPanelSettings) {
        if (!wcscmp(ps.key, key)) {
            return ps.defaultValue;
        }
    }
    return !wcscmp(key, L"gap") ? kDefaultGap : 0;
}

// Stored as value + 1 (0 = never set: the default).
int GetSetting(const wchar_t* key) {
    int stored = Wh_GetIntValue(SettingKey(key).c_str(), 0);
    return stored ? stored - 1 : DefaultSetting(key);
}

void SetSetting(const wchar_t* key, int value) {
    Wh_SetIntValue(SettingKey(key).c_str(), value + 1);
}

void ResetSettings() {
    for (auto& ps : kPanelSettings) {
        Wh_SetIntValue(SettingKey(ps.key).c_str(), 0);
    }
    Wh_SetIntValue(SettingKey(L"gap").c_str(), 0);
    Wh_SetIntValue(SettingKey(L"sound").c_str(), 0);
}

// Applies new settings right away on this (the panel's) thread: undo
// everything, then redo it for the list and Focus already on screen.
void ApplySettingsNow(wux::DependencyObject const& root) {
    Wh_Log(L"Applying settings from the panel");
    auto list = FindByClass(root, L"ActionCenter.NotificationListView", 6000)
                    .try_as<wuxc::ListViewBase>();
    auto focus = FindByClass(root, L"ActionCenter.FocusSessionControl", 6000);
    if (list) {
        GuardFocusForDismiss(list);  // Keep focus (and the panel) open.
    }
    CleanupForCurrentThread();
    LoadSettings();
    BumpEventsRevision();  // Explorer follows the toggle.
    if (focus) {
        OnElementAdded(focus, L"ActionCenter.FocusSessionControl");
    }
    if (list) {
        OnElementAdded(list, L"ActionCenter.NotificationListView");
    } else {
        Wh_Log(L"Settings: notification list not found");
    }
}

struct SettingsPage {
    winrt::weak_ref<wuxc::Grid> host;  // Clips the sliding page.
    winrt::weak_ref<wuxc::Grid> page;
    std::vector<std::pair<winrt::weak_ref<wux::UIElement>, double>> hidden;
    bool open = false;
    bool changed = false;
    wuc::CoreWindow window{nullptr};
    winrt::event_token visibilityToken{};
    winrt::event_token activatedToken{};
};
thread_local SettingsPage t_page;

void CloseSettingsPage(bool animate);

// The panel closing (hidden or losing activation) closes the page at once, so
// it never shows again on the next open.
void WatchPanelClose() {
    auto window = wuc::CoreWindow::GetForCurrentThread();
    if (!window || t_page.visibilityToken) {
        return;
    }
    t_page.window = window;
    t_page.visibilityToken = window.VisibilityChanged(
        [](wuc::CoreWindow const&, wuc::VisibilityChangedEventArgs const& e) {
            if (!e.Visible()) {
                CloseSettingsPage(false);
            }
        });
    t_page.activatedToken = window.Activated(
        [](wuc::CoreWindow const&, wuc::WindowActivatedEventArgs const& e) {
            if (e.WindowActivationState() ==
                wuc::CoreWindowActivationState::Deactivated) {
                CloseSettingsPage(false);
            }
        });
}

void UnwatchPanelClose() {
    if (auto window = t_page.window) {
        try {
            window.VisibilityChanged(t_page.visibilityToken);
            window.Activated(t_page.activatedToken);
        } catch (...) {
        }
    }
    t_page.window = nullptr;
    t_page.visibilityToken = {};
    t_page.activatedToken = {};
}

wux::Media::Animation::Storyboard SlideStoryboard(wux::UIElement const& page,
                                                  double fromX,
                                                  double toX,
                                                  double fromO,
                                                  double toO,
                                                  bool easeOut) {
    namespace wuxma = wuxm::Animation;
    auto tt = ShiftTransform(page);
    auto duration =
        wux::DurationHelper::FromTimeSpan(std::chrono::milliseconds(250));
    wuxma::CubicEase ease;
    ease.EasingMode(easeOut ? wuxma::EasingMode::EaseOut
                            : wuxma::EasingMode::EaseIn);
    wuxma::Storyboard sb;
    wuxma::DoubleAnimation move;
    move.From(fromX);
    move.To(toX);
    move.Duration(duration);
    move.EasingFunction(ease);
    wuxma::Storyboard::SetTarget(move, tt);
    wuxma::Storyboard::SetTargetProperty(move, L"TranslateX");
    sb.Children().Append(move);
    wuxma::DoubleAnimation fade;
    fade.From(fromO);
    fade.To(toO);
    fade.Duration(duration);
    wuxma::Storyboard::SetTarget(fade, page);
    wuxma::Storyboard::SetTargetProperty(fade, L"Opacity");
    sb.Children().Append(fade);
    return sb;
}

void FadeSiblings(bool show) {
    namespace wuxma = wuxm::Animation;
    for (auto& [weak, opacity] : t_page.hidden) {
        auto e = weak.get();
        if (!e) {
            continue;
        }
        wuxma::Storyboard sb;
        wuxma::DoubleAnimation fade;
        fade.To(show ? opacity : 0.0);
        fade.Duration(
            wux::DurationHelper::FromTimeSpan(std::chrono::milliseconds(200)));
        fade.EnableDependentAnimation(true);
        wuxma::Storyboard::SetTarget(fade, e);
        wuxma::Storyboard::SetTargetProperty(fade, L"Opacity");
        sb.Children().Append(fade);
        e.IsHitTestVisible(show);
        if (show) {
            winrt::weak_ref<wux::UIElement> w = weak;
            double o = opacity;
            sb.Completed([sb, w, o](wf::IInspectable const&,
                                    wf::IInspectable const&) mutable {
                sb.Stop();
                if (auto el = w.get()) {
                    el.Opacity(o);
                }
            });
        }
        sb.Begin();
    }
}

void CloseSettingsPage(bool animate) {
    auto host = t_page.host.get();
    auto page = t_page.page.get();
    if (!t_page.open || !host || !page) {
        return;
    }
    t_page.open = false;
    UnwatchPanelClose();
    if (animate) {
        FadeSiblings(true);
    } else {
        for (auto& [weak, opacity] : t_page.hidden) {
            if (auto e = weak.get()) {
                e.Opacity(opacity);
                e.IsHitTestVisible(true);
            }
        }
    }
    bool changed = t_page.changed;
    t_page.changed = false;
    auto finish = [changed, weakHost = t_page.host]() {
        auto h = weakHost.get();
        if (!h) {
            return;
        }
        h.Visibility(wux::Visibility::Collapsed);
        if (!changed) {
            return;
        }
        // The page root, which holds both the list and Focus.
        wux::DependencyObject root = h;
        for (int i = 0; i < 4 && root; i++) {
            root = wuxm::VisualTreeHelper::GetParent(root);
        }
        if (!root) {
            return;
        }
        winrt::weak_ref<wux::DependencyObject> weakRoot =
            winrt::make_weak(root);
        h.Dispatcher().RunAsync(
            winrt::Windows::UI::Core::CoreDispatcherPriority::Normal,
            [weakRoot]() {
                try {
                    if (auto r = weakRoot.get()) {
                        ApplySettingsNow(r);
                    }
                } catch (...) {
                    Wh_Log(L"Apply settings error %08X", winrt::to_hresult());
                }
            });
    };
    if (!animate) {
        finish();
        return;
    }
    auto sb = SlideStoryboard(page, 0, page.ActualWidth(), 1, 0, false);
    sb.Completed([finish](wf::IInspectable const&, wf::IInspectable const&) {
        finish();
    });
    sb.Begin();
}

wux::FrameworkElement SettingRow(const wchar_t* glyph,
                                 const wchar_t* label,
                                 const wchar_t* description,
                                 wux::FrameworkElement const& control) {
    wuxc::Grid row;
    row.MinHeight(52);
    row.Padding({0, 6, 0, 6});
    row.ColumnSpacing(12);
    wuxc::ColumnDefinition c0, c1, c2;
    c0.Width(wux::GridLengthHelper::Auto());
    c1.Width(
        wux::GridLengthHelper::FromValueAndType(1, wux::GridUnitType::Star));
    c2.Width(wux::GridLengthHelper::Auto());
    row.ColumnDefinitions().Append(c0);
    row.ColumnDefinitions().Append(c1);
    row.ColumnDefinitions().Append(c2);
    wuxc::FontIcon icon;
    icon.FontFamily(wuxm::FontFamily(L"Segoe Fluent Icons, Segoe MDL2 Assets"));
    icon.Glyph(glyph);
    icon.FontSize(16);
    icon.Width(20);
    icon.VerticalAlignment(wux::VerticalAlignment::Center);
    row.Children().Append(icon);
    wuxc::StackPanel texts;
    texts.VerticalAlignment(wux::VerticalAlignment::Center);
    wuxc::Grid::SetColumn(texts, 1);
    wuxc::TextBlock title;
    title.Text(label);
    title.FontSize(13);
    title.TextWrapping(wux::TextWrapping::Wrap);
    texts.Children().Append(title);
    if (description && *description) {
        wuxc::TextBlock desc;
        desc.Text(description);
        desc.FontSize(11);
        desc.Opacity(0.7);
        desc.TextWrapping(wux::TextWrapping::Wrap);
        texts.Children().Append(desc);
    }
    row.Children().Append(texts);
    if (control) {
        control.VerticalAlignment(wux::VerticalAlignment::Center);
        wuxc::Grid::SetColumn(control, 2);
        row.Children().Append(control);
    }
    return row;
}

wuxc::TextBlock SectionTitle(const wchar_t* text) {
    wuxc::TextBlock t;
    t.Text(text);
    t.FontSize(12);
    t.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
    t.Margin({0, 4, 0, 2});
    return t;
}

// A page in the calendar card: the calendar's darker header row (back arrow,
// title, optional button on the right) over its lighter body, which scrolls.
wuxc::Grid PageShell(wux::FrameworkElement const& card,
                     const wchar_t* titleText,
                     wuxc::StackPanel& list,
                     wux::FrameworkElement const& headerButton) {
    wuxc::Grid page;  // On the calendar card's own background.
    page.Background(
        wuxm::SolidColorBrush(winrt::Windows::UI::Colors::Transparent()));
    wuxc::RowDefinition r1, r2;
    r2.Height(
        wux::GridLengthHelper::FromValueAndType(1, wux::GridUnitType::Star));
    page.RowDefinitions().Append(r1);
    page.RowDefinitions().Append(r2);

    auto calendarBody = FindByName(card, L"CalendarControlScrollViewer", 800)
                            .try_as<wuxc::Control>();
    double headerHeight = 48;
    if (calendarBody && calendarBody.ActualHeight() > 0) {
        double y =
            calendarBody.TransformToVisual(card).TransformPoint({0, 0}).Y;
        if (y > 24 && y < 120) {
            headerHeight = y;
        }
    }
    r1.Height(wux::GridLengthHelper::FromPixels(headerHeight));

    wuxc::Grid headerRow;
    headerRow.Padding({8, 0, 12, 0});
    wuxc::ColumnDefinition hc1, hc2;
    hc1.Width(
        wux::GridLengthHelper::FromValueAndType(1, wux::GridUnitType::Star));
    hc2.Width(wux::GridLengthHelper::Auto());
    headerRow.ColumnDefinitions().Append(hc1);
    headerRow.ColumnDefinitions().Append(hc2);
    wuxc::StackPanel header;
    header.Orientation(wuxc::Orientation::Horizontal);
    header.Spacing(8);
    header.VerticalAlignment(wux::VerticalAlignment::Center);
    wuxc::Button back;
    back.Width(36);
    back.Height(36);
    back.Padding({0, 0, 0, 0});
    back.Background(
        wuxm::SolidColorBrush(winrt::Windows::UI::Colors::Transparent()));
    back.BorderThickness({0, 0, 0, 0});
    back.CornerRadius({4, 4, 4, 4});
    wuxc::FontIcon backIcon;
    backIcon.FontFamily(
        wuxm::FontFamily(L"Segoe Fluent Icons, Segoe MDL2 Assets"));
    backIcon.Glyph(L"");
    backIcon.FontSize(14);
    back.Content(backIcon);
    wux::Automation::AutomationProperties::SetName(back, L"Back");
    back.Click([](wf::IInspectable const&, wux::RoutedEventArgs const&) {
        CloseSettingsPage(true);
    });
    header.Children().Append(back);
    wuxc::TextBlock title;
    title.Text(titleText);
    title.FontSize(14);
    title.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
    title.VerticalAlignment(wux::VerticalAlignment::Center);
    header.Children().Append(title);
    headerRow.Children().Append(header);
    if (headerButton) {
        headerButton.VerticalAlignment(wux::VerticalAlignment::Center);
        wuxc::Grid::SetColumn(headerButton, 1);
        headerRow.Children().Append(headerButton);
    }
    page.Children().Append(headerRow);

    wuxc::ScrollViewer scroll;
    scroll.VerticalScrollBarVisibility(wuxc::ScrollBarVisibility::Hidden);
    wuxc::Grid::SetRow(scroll, 1);
    if (calendarBody) {
        scroll.Background(calendarBody.Background());
        scroll.BorderBrush(calendarBody.BorderBrush());
        scroll.BorderThickness(calendarBody.BorderThickness());
        scroll.CornerRadius(calendarBody.CornerRadius());
    }
    list = wuxc::StackPanel();
    list.Padding({16, 8, 16, 12});
    scroll.Content(list);
    page.Children().Append(scroll);
    return page;
}

wuxc::Grid BuildSettingsPage(wux::FrameworkElement const& card) {
    wuxc::StackPanel list{nullptr};
    auto page = PageShell(card, L"Settings", list, nullptr);

    list.Children().Append(SectionTitle(L"Notifications"));
    for (auto& ps : kPanelSettings) {
        wuxc::ToggleSwitch toggle;
        toggle.OnContent(nullptr);
        toggle.OffContent(nullptr);
        toggle.MinWidth(0);
        toggle.Width(40);  // Just the switch, no On/Off label space.
        toggle.IsOn(GetSetting(ps.key) != 0);
        wux::Automation::AutomationProperties::SetName(toggle, ps.label);
        const wchar_t* key = ps.key;
        toggle.Toggled([key](wf::IInspectable const& sender,
                             wux::RoutedEventArgs const&) {
            try {
                SetSetting(key, sender.as<wuxc::ToggleSwitch>().IsOn() ? 1 : 0);
                t_page.changed = true;
            } catch (...) {
            }
        });
        list.Children().Append(
            SettingRow(ps.glyph, ps.label, ps.description, toggle));
    }

    wuxc::TextBlock gapValue;
    gapValue.Text(winrt::to_hstring(GetSetting(L"gap")) + L" px");
    gapValue.Opacity(0.7);
    gapValue.FontSize(12);
    list.Children().Append(
        SettingRow(L"", L"Gap between cards", L"", gapValue));
    wuxc::Slider gap;
    gap.Minimum(0);
    gap.Maximum(32);
    gap.StepFrequency(1);
    gap.Value(GetSetting(L"gap"));
    gap.Margin({32, -10, 0, 0});
    winrt::weak_ref<wuxc::TextBlock> weakValue = winrt::make_weak(gapValue);
    gap.ValueChanged(
        [weakValue](wf::IInspectable const&,
                    wuxc::Primitives::RangeBaseValueChangedEventArgs const& e) {
            try {
                int v = (int)std::lround(e.NewValue());
                SetSetting(L"gap", v);
                t_page.changed = true;
                if (auto l = weakValue.get()) {
                    l.Text(winrt::to_hstring(v) + L" px");
                }
            } catch (...) {
            }
        });
    list.Children().Append(gap);

    list.Children().Append(SectionTitle(L"Calendar events"));
    wuxc::ComboBox sound;
    sound.MinWidth(120);
    for (auto& snd : kSounds) {
        sound.Items().Append(winrt::box_value(snd.label));
    }
    sound.SelectedIndex(std::clamp(GetSetting(L"sound"), 0, kSoundCount - 1));
    wux::Automation::AutomationProperties::SetName(sound, L"Reminder sound");
    sound.SelectionChanged([](wf::IInspectable const& sender,
                              wuxc::SelectionChangedEventArgs const&) {
        try {
            int i = sender.as<wuxc::ComboBox>().SelectedIndex();
            if (i >= 0) {
                PreviewSound(i);
                SetSetting(L"sound", i);
                BumpEventsRevision();  // Reminders already set get it too.
            }
        } catch (...) {
        }
    });
    list.Children().Append(SettingRow(L"\uE767", L"Reminder sound",
                                      L"Windows' built-in sounds", sound));
    wuxc::Button wipe;
    wipe.Content(winrt::box_value(L"Delete"));
    wipe.Click([](wf::IInspectable const& sender, wux::RoutedEventArgs const&) {
        try {
            auto button = sender.as<wuxc::Button>();
            LoadEvents();
            int past = (int)SavedEventCount();
            wuxc::StackPanel body;
            body.Spacing(12);
            body.MaxWidth(260);
            wuxc::TextBlock text;
            text.TextWrapping(wux::TextWrapping::Wrap);
            text.Text(past ? L"Delete " + std::to_wstring(past) +
                                 (past == 1 ? L" event?" : L" events?") +
                                 L" This can't be undone."
                           : L"There are no events.");
            body.Children().Append(text);
            wuxc::Flyout confirm;
            if (past) {
                wuxc::Button yes;
                yes.Content(winrt::box_value(L"Delete"));
                yes.HorizontalAlignment(wux::HorizontalAlignment::Right);
                try {
                    if (auto style =
                            wux::Application::Current().Resources().TryLookup(
                                winrt::box_value(L"AccentButtonStyle"))) {
                        yes.Style(style.as<wux::Style>());
                    }
                } catch (...) {
                }
                auto weakConfirm = winrt::make_weak(confirm);
                yes.Click([weakConfirm](wf::IInspectable const&,
                                        wux::RoutedEventArgs const&) {
                    try {
                        DeleteAllEvents();
                        if (auto c = weakConfirm.get()) {
                            c.Hide();
                        }
                    } catch (...) {
                        Wh_Log(L"Delete events error %08X",
                               winrt::to_hresult());
                    }
                });
                body.Children().Append(yes);
            }
            confirm.Content(body);
            if (auto xr = button.XamlRoot()) {
                confirm.XamlRoot(xr);
            }
            confirm.ShowAt(button);
        } catch (...) {
            Wh_Log(L"Delete events error %08X", winrt::to_hresult());
        }
    });
    list.Children().Append(
        SettingRow(L"", L"All events",
                   L"Deletes every saved event and its reminders", wipe));

    wuxc::HyperlinkButton reset;
    reset.Content(winrt::box_value(winrt::hstring(L"Reset to defaults")));
    reset.Margin({-12, 8, 0, 0});
    reset.Click([](wf::IInspectable const&, wux::RoutedEventArgs const&) {
        ResetSettings();
        t_page.changed = true;
        CloseSettingsPage(true);
    });
    list.Children().Append(reset);
    return page;
}

// A page opens inside the calendar card itself (same card, its content
// fades out while the page slides in).
void OpenPage(wux::FrameworkElement const& calendar,
              wuxc::Grid (*build)(wux::FrameworkElement const&)) {
    auto card = calendar.try_as<wuxc::Grid>();
    if (!card || t_page.open) {
        return;
    }
    auto host = t_page.host.get();
    if (host && wuxm::VisualTreeHelper::GetParent(host) != card) {
        host = nullptr;
    }
    if (!host) {
        host = wuxc::Grid();
        host.Tag(winrt::box_value(winrt::hstring(L"nc-flat-settings")));
        wuxc::Grid::SetRowSpan(host,
                               std::max<int>(1, card.RowDefinitions().Size()));
        wuxc::Grid::SetColumnSpan(
            host, std::max<int>(1, card.ColumnDefinitions().Size()));
        wuxc::Canvas::SetZIndex(host, 100);
        // Clipped to the card so the page slides in from its edge.
        winrt::weak_ref<wuxc::Grid> weakHost = winrt::make_weak(host);
        host.SizeChanged([weakHost](wf::IInspectable const&,
                                    wux::SizeChangedEventArgs const& e) {
            if (auto h = weakHost.get()) {
                wuxm::RectangleGeometry clip;
                clip.Rect({0, 0, e.NewSize().Width, e.NewSize().Height});
                h.Clip(clip);
            }
        });
        card.Children().Append(host);
        t_page.host = winrt::make_weak(host);
    }
    host.Children().Clear();
    // Exactly the card's current height: the page never makes the panel
    // taller; a long page scrolls.
    host.MaxHeight(calendar.ActualHeight());
    auto page = build(calendar);
    host.Children().Append(page);
    t_page.page = winrt::make_weak(page);
    host.Visibility(wux::Visibility::Visible);

    t_page.hidden.clear();
    for (auto child : card.Children()) {
        if (child != host) {
            t_page.hidden.push_back({winrt::make_weak(child), child.Opacity()});
        }
    }
    t_page.open = true;
    t_page.changed = false;
    WatchPanelClose();
    FadeSiblings(false);
    double width = calendar.ActualWidth();
    page.Opacity(0);
    SlideStoryboard(page, width, 0, 0, 1, true).Begin();
}

void RemoveSettingsPage() {
    UnwatchPanelClose();
    if (t_page.open) {
        t_page.open = false;
        for (auto& [weak, opacity] : t_page.hidden) {
            if (auto e = weak.get()) {
                e.Opacity(opacity);
                e.IsHitTestVisible(true);
            }
        }
    }
    t_page.hidden.clear();
    if (auto host = t_page.host.get()) {
        if (auto parent =
                wuxm::VisualTreeHelper::GetParent(host).try_as<wuxc::Panel>()) {
            uint32_t index;
            if (parent.Children().IndexOf(host, index)) {
                parent.Children().RemoveAt(index);
            }
        }
    }
    t_page = {};
}

wux::FrameworkElement FindCalendar(wux::FrameworkElement const& panel) {
    wux::DependencyObject up = panel;
    for (int i = 0; i < 8 && up; i++) {
        up = wuxm::VisualTreeHelper::GetParent(up);
        if (up) {
            if (auto c = FindByName(up, L"CalendarCenterGrid", 800)) {
                return c;
            }
        }
    }
    return nullptr;
}

void OpenSettingsPage(wux::FrameworkElement const& calendar) {
    OpenPage(calendar, BuildSettingsPage);
}

// The gear (settings) button: left of the calendar's
// expand/collapse arrow, same style and size.
wuxc::Button CalendarRowButton(wuxc::Button const& arrow,
                               int slot,
                               const wchar_t* glyph,
                               const wchar_t* name) {
    wuxc::Button b;
    b.Tag(winrt::box_value(winrt::hstring(L"nc-flat-gear")));
    if (auto style = arrow.Style()) {
        b.Style(style);
    }
    b.Width(arrow.ActualWidth());
    b.Height(arrow.ActualHeight());
    b.Padding(arrow.Padding());
    b.Margin(arrow.Margin());
    b.Background(arrow.Background());
    b.BorderBrush(arrow.BorderBrush());
    b.BorderThickness(arrow.BorderThickness());
    b.CornerRadius(arrow.CornerRadius());
    b.VerticalAlignment(arrow.VerticalAlignment());
    b.HorizontalAlignment(arrow.HorizontalAlignment());
    // Moved left by a render offset, so the arrow's column keeps its size.
    wuxm::TranslateTransform shift;
    shift.X(-(arrow.ActualWidth() + 6) * slot);
    b.RenderTransform(shift);
    wuxc::Grid::SetRow(b, wuxc::Grid::GetRow(arrow));
    wuxc::Grid::SetColumn(b, wuxc::Grid::GetColumn(arrow));
    wuxc::Grid::SetRowSpan(b, wuxc::Grid::GetRowSpan(arrow));
    wuxc::Grid::SetColumnSpan(b, wuxc::Grid::GetColumnSpan(arrow));
    wuxc::FontIcon icon;
    icon.FontFamily(wuxm::FontFamily(L"Segoe Fluent Icons, Segoe MDL2 Assets"));
    icon.Glyph(glyph);
    icon.FontSize(14);
    b.Content(icon);
    wux::Automation::AutomationProperties::SetName(b, name);
    return b;
}

void AddSettingsGear(wux::FrameworkElement const& panel, PanelExtras& extras) {
    if (extras.gear.get()) {
        return;
    }
    auto calendar = FindCalendar(panel);
    if (!calendar || calendar.ActualWidth() <= 0) {
        return;
    }
    auto arrow = FindByName(calendar, L"ExpandCollapseButton", 800)
                     .try_as<wuxc::Button>();
    if (!arrow || arrow.ActualWidth() <= 0) {
        return;
    }
    auto parent =
        wuxm::VisualTreeHelper::GetParent(arrow).try_as<wuxc::Panel>();
    if (!parent) {
        return;
    }
    winrt::weak_ref<wux::FrameworkElement> weakCal = winrt::make_weak(calendar);
    auto gear = CalendarRowButton(arrow, 1, L"", L"Notification settings");
    gear.Click([weakCal](wf::IInspectable const&, wux::RoutedEventArgs const&) {
        try {
            if (auto c = weakCal.get()) {
                OpenSettingsPage(c);
            }
        } catch (...) {
            Wh_Log(L"Settings page error %08X", winrt::to_hresult());
        }
    });
    parent.Children().Append(gear);
    extras.gear = winrt::make_weak(gear);
}

void RemoveSettingsGear(PanelExtras& extras) {
    RemoveSettingsPage();
    for (auto& weak : {extras.gear}) {
        if (auto b = weak.get()) {
            if (auto parent = wuxm::VisualTreeHelper::GetParent(b)
                                  .try_as<wuxc::Panel>()) {
                uint32_t index;
                if (parent.Children().IndexOf(b, index)) {
                    parent.Children().RemoveAt(index);
                }
            }
        }
    }
}

////////////////////////////////////////////////////////////////////////////////
// Calendar events: click a date to add events (a title, an optional time and
// reminder). Dates with events get Windows' own density bars under the
// number. Saved in the mod's storage; reminders are toasts scheduled with
// Windows, so they arrive even while the panel is closed.

namespace wun = winrt::Windows::UI::Notifications;

struct CalEvent {
    uint32_t id = 0;
    int y = 0, m = 0, d = 0;
    int minutes = -1;  // Time of day; -1 = no time.
    int remind = 0;    // Index into kRemind.
    std::wstring title;
};

struct RemindPreset {
    const wchar_t* label;
    int before;  // Minutes before the time; -1 = no reminder.
};
// Reminders before the time also remind again at the time.
const RemindPreset kRemind[] = {
    {L"No reminder", -1},
    {L"At time", 0},
    {L"15 min before + at time", 15},
    {L"1 hour before + at time", 60},
    {L"1 day before + at time", 1440},
};
constexpr int kRemindCount = ARRAYSIZE(kRemind);
constexpr wchar_t kToastGroup[] = L"ncr-events";

std::vector<CalEvent> g_events;
bool g_eventsLoaded = false;

void LoadEvents() {
    if (g_eventsLoaded) {
        return;
    }
    g_eventsLoaded = true;
    g_events.clear();
    std::vector<WCHAR> buf(1 << 17);
    Wh_GetStringValue(L"events", buf.data(), buf.size());
    std::wstring_view all(buf.data());
    size_t pos = 0;
    while (pos < all.size()) {
        size_t end = all.find(L'\n', pos);
        if (end == std::wstring_view::npos) {
            end = all.size();
        }
        std::wstring_view line = all.substr(pos, end - pos);
        pos = end + 1;
        // id \t yyyy-mm-dd \t minutes \t reminder \t title
        std::wstring f[4];
        size_t p = 0;
        int k = 0;
        for (; k < 4; k++) {
            size_t t = line.find(L'\t', p);
            if (t == std::wstring_view::npos) {
                break;
            }
            f[k] = std::wstring(line.substr(p, t - p));
            p = t + 1;
        }
        if (k != 4) {
            continue;
        }
        CalEvent e;
        e.id = (uint32_t)wcstoul(f[0].c_str(), nullptr, 10);
        if (swscanf_s(f[1].c_str(), L"%d-%d-%d", &e.y, &e.m, &e.d) != 3) {
            continue;
        }
        e.minutes = _wtoi(f[2].c_str());
        if (e.minutes < -1 || e.minutes >= 24 * 60) {
            e.minutes = -1;
        }
        e.remind = std::clamp(_wtoi(f[3].c_str()), 0, kRemindCount - 1);
        e.title = std::wstring(line.substr(p));
        if (!e.title.empty()) {
            g_events.push_back(std::move(e));
        }
    }
    Wh_Log(L"Calendar events: %zu loaded", g_events.size());
}

// Reminders are scheduled from Explorer (see the end of the file): the
// notification center runs sandboxed and can't send them as "Windows
// Calendar". A new revision tells Explorer to schedule them again.
void BumpEventsRevision() {
    Wh_SetIntValue(L"eventsRev", Wh_GetIntValue(L"eventsRev", 0) + 1);
}

void SaveEvents() {
    std::wstring all;
    for (auto& e : g_events) {
        WCHAR head[96];
        swprintf_s(head, L"%u\t%04d-%02d-%02d\t%d\t%d\t", e.id, e.y, e.m, e.d,
                   e.minutes, e.remind);
        all += head;
        all += e.title;
        all += L'\n';
    }
    Wh_SetStringValue(L"events", all.c_str());
    BumpEventsRevision();
}

size_t SavedEventCount() {
    return g_events.size();
}

void PaintAllDays(wuxc::CalendarView const& cv, bool clear);

// Explorer cancels their reminders (it follows the saved events).
void DeleteAllEvents() {
    size_t n = g_events.size();
    g_events.clear();
    SaveEvents();
    for (auto& e : t_panelExtras) {
        if (auto cv = e.calView.get()) {
            PaintAllDays(cv, false);
        }
    }
    Wh_Log(L"Deleted all %zu events", n);
}

bool LocalDateOf(wf::DateTime dt, int& y, int& m, int& d) {
    int64_t t = dt.time_since_epoch().count();  // 100 ns since 1601 (UTC).
    FILETIME ft{(DWORD)t, (DWORD)(t >> 32)};
    SYSTEMTIME u, l;
    if (!FileTimeToSystemTime(&ft, &u) ||
        !SystemTimeToTzSpecificLocalTime(nullptr, &u, &l)) {
        return false;
    }
    y = l.wYear;
    m = l.wMonth;
    d = l.wDay;
    return true;
}

wf::DateTime LocalDateTime(int y, int m, int d, int minutes) {
    SYSTEMTIME l{};
    l.wYear = (WORD)y;
    l.wMonth = (WORD)m;
    l.wDay = (WORD)d;
    l.wHour = (WORD)(minutes / 60);
    l.wMinute = (WORD)(minutes % 60);
    SYSTEMTIME u;
    FILETIME ft{};
    if (TzSpecificLocalTimeToSystemTime(nullptr, &l, &u)) {
        SystemTimeToFileTime(&u, &ft);
    }
    int64_t t = ((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return wf::DateTime{wf::TimeSpan{t}};
}

std::wstring EventTimeText(int minutes) {
    SYSTEMTIME st{};
    st.wYear = 2000;
    st.wMonth = 1;
    st.wDay = 1;
    st.wHour = (WORD)(minutes / 60);
    st.wMinute = (WORD)(minutes % 60);
    WCHAR buf[64] = L"";
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, buf,
                    ARRAYSIZE(buf));
    return buf;
}

std::wstring EventDateText(int y, int m, int d) {
    SYSTEMTIME st{};
    st.wYear = (WORD)y;
    st.wMonth = (WORD)m;
    st.wDay = (WORD)d;
    WCHAR buf[96] = L"";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, L"dddd, MMMM d", buf,
                    ARRAYSIZE(buf), nullptr);
    return buf;
}

std::wstring XmlEscape(std::wstring_view s) {
    std::wstring out;
    for (wchar_t c : s) {
        switch (c) {
            case L'&':
                out += L"&amp;";
                break;
            case L'<':
                out += L"&lt;";
                break;
            case L'>':
                out += L"&gt;";
                break;
            case L'"':
                out += L"&quot;";
                break;
            case L'\'':
                out += L"&apos;";
                break;
            default:
                out += c;
        }
    }
    return out;
}

constexpr wchar_t kCalendarAumid[] =
    L"Windhawk.NotificationCenterRemastered.Calendar";

// Rounded rectangle path (GDI+ has none).
void AddRoundRect(Gdiplus::GraphicsPath& p,
                  float l,
                  float t,
                  float r,
                  float b,
                  float radius) {
    float d = radius * 2;
    p.AddArc(l, t, d, d, 180, 90);
    p.AddArc(r - d, t, d, d, 270, 90);
    p.AddArc(r - d, b - d, d, d, 0, 90);
    p.AddArc(l, b - d, d, d, 90, 90);
    p.CloseFigure();
}

void FillRound(Gdiplus::Graphics& g,
               Gdiplus::Brush const& brush,
               float l,
               float t,
               float r,
               float b,
               float radius) {
    Gdiplus::GraphicsPath p;
    AddRoundRect(p, l, t, r, b, radius);
    g.FillPath(&brush, &p);
}

// A Windows 11 style calendar icon: a blue gradient tile with a white
// calendar page (light header, two rings, a grid of days, one picked).
std::wstring WriteCalendarIcon() {
    WCHAR dir[MAX_PATH];
    if (!ExpandEnvironmentStringsW(
            L"%LOCALAPPDATA%\\NotificationCenterRemastered", dir,
            ARRAYSIZE(dir))) {
        return L"";
    }
    CreateDirectoryW(dir, nullptr);
    // New name per design: Windows caches app icons by path.
    std::wstring path = std::wstring(dir) + L"\\calendar-v2.png";
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
        return L"";
    }
    bool ok = false;
    {
        const float S = 256;
        Gdiplus::Bitmap bmp((INT)S, (INT)S, PixelFormat32bppARGB);
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        Gdiplus::LinearGradientBrush tile(
            Gdiplus::PointF(0, 8), Gdiplus::PointF(0, S - 8),
            Gdiplus::Color(255, 0x4C, 0xB0, 0xFF),
            Gdiplus::Color(255, 0x0A, 0x5C, 0xD6));
        FillRound(g, tile, 8, 8, S - 8, S - 8, 56);

        const float L = 52, T = 64, R = 204, B = 200;
        Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255, 255));
        Gdiplus::SolidBrush header(Gdiplus::Color(255, 0xD8, 0xEC, 0xFF));
        Gdiplus::SolidBrush blue(Gdiplus::Color(255, 0x1A, 0x6F, 0xE0));
        Gdiplus::SolidBrush pale(Gdiplus::Color(255, 0x9C, 0xC8, 0xF5));
        FillRound(g, white, L, T, R, B, 22);
        // Header: rounded at the top only.
        FillRound(g, header, L, T, R, T + 44, 22);
        g.FillRectangle(&header, L, T + 22, R - L, 22.f);
        // Rings.
        for (float x : {92.f, 164.f}) {
            FillRound(g, white, x - 9, T - 18, x + 9, T + 18, 9);
            FillRound(g, blue, x - 5, T - 14, x + 5, T + 14, 5);
        }
        // Days: 2 rows of 3, the middle of the first picked.
        float cw = (R - L - 40) / 3;
        for (int row = 0; row < 2; row++) {
            for (int col = 0; col < 3; col++) {
                float x = L + 20 + col * cw, y = T + 62 + row * 36;
                FillRound(g,
                          row == 0 && col == 1 ? (Gdiplus::Brush&)blue
                                               : (Gdiplus::Brush&)pale,
                          x + 6, y, x + cw - 6, y + 24, 6);
            }
        }
        // PNG encoder.
        CLSID png{0x557cf406,
                  0x1a04,
                  0x11d3,
                  {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
        ok = bmp.Save(path.c_str(), &png, nullptr) == Gdiplus::Ok;
    }
    Gdiplus::GdiplusShutdown(token);
    if (!ok) {
        Wh_Log(L"Event reminders: icon not saved");
        return L"";
    }
    return path;
}

// "Windows Calendar" with a calendar icon, as its own app for notifications.
bool RegisterCalendarApp() {
    std::wstring key =
        std::wstring(L"Software\\Classes\\AppUserModelId\\") + kCalendarAumid;
    HKEY h;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &h, nullptr) != ERROR_SUCCESS) {
        Wh_Log(L"Event reminders: can't register the app name");
        return false;
    }
    auto set = [&](const wchar_t* name, std::wstring const& value) {
        RegSetValueExW(h, name, 0, REG_EXPAND_SZ, (const BYTE*)value.c_str(),
                       (DWORD)((value.size() + 1) * sizeof(wchar_t)));
    };
    set(L"DisplayName", L"Windows Calendar");
    std::wstring icon = WriteCalendarIcon();
    if (!icon.empty()) {
        set(L"IconUri", icon);
    }
    RegCloseKey(h);
    return true;
}

// Explorer: "Windows Calendar" (registered above).
wun::ToastNotifier EventNotifier() {
    static wun::ToastNotifier notifier{nullptr};
    if (!notifier) {
        try {
            notifier = wun::ToastNotificationManager::CreateToastNotifier(
                kCalendarAumid);
            Wh_Log(L"Event reminders: as Windows Calendar (setting %d)",
                   (int)notifier.Setting());
        } catch (...) {
            Wh_Log(L"Event reminders: notifier error %08X",
                   winrt::to_hresult());
        }
    }
    return notifier;
}

// The notification center's own scheduled reminders (from older versions).
void UnscheduleOwnEvents() {
    try {
        auto own = wun::ToastNotificationManager::CreateToastNotifier();
        for (auto const& t : own.GetScheduledToastNotifications()) {
            if (std::wstring_view(t.Group()) == kToastGroup) {
                own.RemoveFromSchedule(t);
            }
        }
    } catch (...) {
    }
}

std::wstring EventTagPrefix(uint32_t id) {
    return L"e" + std::to_wstring(id) + L"-";
}

void UnscheduleEvents(const uint32_t* onlyId) {
    std::wstring prefix = onlyId ? EventTagPrefix(*onlyId) : L"";
    auto notifier = EventNotifier();
    if (!notifier) {
        return;
    }
    try {
        for (auto const& t : notifier.GetScheduledToastNotifications()) {
            if (std::wstring_view(t.Group()) != kToastGroup) {
                continue;
            }
            if (!prefix.empty() &&
                std::wstring_view(t.Tag()).substr(0, prefix.size()) != prefix) {
                continue;
            }
            notifier.RemoveFromSchedule(t);
        }
    } catch (...) {
        Wh_Log(L"Event reminders: unschedule error %08X", winrt::to_hresult());
    }
}

// A reminder: stays until acted on, with Windows' own Snooze (it brings
// the reminder back by itself) and Dismiss, and the chosen sound.
std::wstring ReminderXml(std::wstring_view title, std::wstring_view when) {
    auto& snd = kSounds[std::clamp(GetSetting(L"sound"), 0, kSoundCount - 1)];
    std::wstring audio =
        !snd.src ? L"<audio silent=\"true\"/>"
                 : std::wstring(L"<audio src=\"") + snd.src + L"\" loop=\"" +
                       (snd.loop ? L"true" : L"false") + L"\"/>";
    // Looping sounds keep playing only in an alarm.
    const wchar_t* scenario = snd.loop ? L"alarm" : L"reminder";
    return std::wstring(L"<toast scenario=\"") + scenario +
           L"\"><visual><binding template=\"ToastGeneric\"><text>" +
           XmlEscape(title) + L"</text><text>" + XmlEscape(when) +
           L"</text></binding></visual><actions>"
           L"<input id=\"snoozeTime\" type=\"selection\" defaultInput=\"5\">"
           L"<selection id=\"5\" content=\"5 minutes\"/>"
           L"<selection id=\"15\" content=\"15 minutes\"/>"
           L"<selection id=\"60\" content=\"1 hour\"/>"
           L"<selection id=\"1440\" content=\"1 day\"/>"
           L"</input>"
           L"<action activationType=\"system\" arguments=\"snooze\" "
           L"hint-inputId=\"snoozeTime\" content=\"\"/>"
           L"<action activationType=\"system\" arguments=\"dismiss\" "
           L"content=\"\"/>"
           L"</actions>" +
           audio + L"</toast>";
}

void ScheduleEvent(CalEvent const& e) {
    if (e.minutes < 0 || kRemind[e.remind].before < 0) {
        return;
    }
    auto notifier = EventNotifier();
    if (!notifier) {
        return;
    }
    int before = kRemind[e.remind].before;
    std::vector<int> offsets{0};
    if (before > 0) {
        offsets.insert(offsets.begin(), before);
    }
    auto start = LocalDateTime(e.y, e.m, e.d, e.minutes);
    auto now = winrt::clock::now();
    std::wstring time = EventTimeText(e.minutes);
    for (size_t k = 0; k < offsets.size(); k++) {
        auto fire = start - std::chrono::minutes(offsets[k]);
        if (fire <= now + std::chrono::seconds(5)) {
            continue;
        }
        std::wstring when;
        if (offsets[k] == 0) {
            when = L"Now · " + time;
        } else if (offsets[k] == 1440) {
            when = L"Tomorrow at " + time;
        } else if (offsets[k] == 60) {
            when = L"In 1 hour · " + time;
        } else {
            when = L"In " + std::to_wstring(offsets[k]) + L" minutes · " + time;
        }
        // A reminder: stays until acted on, with Windows' own Snooze (it
        // brings the reminder back by itself) and Dismiss.
        std::wstring xml = ReminderXml(e.title, when);
        try {
            winrt::Windows::Data::Xml::Dom::XmlDocument doc;
            doc.LoadXml(xml);
            wun::ScheduledToastNotification toast(doc, fire);
            toast.Tag(EventTagPrefix(e.id) + std::to_wstring(k));
            toast.Group(kToastGroup);
            notifier.AddToSchedule(toast);
        } catch (...) {
            Wh_Log(L"Event reminders: schedule error %08X",
                   winrt::to_hresult());
        }
    }
}

int EventCountOn(int y, int m, int d) {
    int n = 0;
    for (auto& e : g_events) {
        n += e.y == y && e.m == m && e.d == d;
    }
    return n;
}

// Dots go in the day's lunar-date line under the number (empty unless a
// lunar calendar is on). Its text is bound by Windows: the binding is kept
// and put back when the dots go.
struct DayDots {
    winrt::weak_ref<wuxc::TextBlock> text;
    wuxd::Binding binding{nullptr};
    wf::IInspectable foreground{nullptr};
    std::wstring want;  // The dots shown.
    int64_t textToken = 0;
};
thread_local std::unordered_map<void*, DayDots> t_dayDots;

void ClearDayDots(void* id, DayDots& dots) {
    auto tb = dots.text.get();
    if (!tb) {
        return;
    }
    if (dots.textToken) {
        tb.UnregisterPropertyChangedCallback(wuxc::TextBlock::TextProperty(),
                                             dots.textToken);
        dots.textToken = 0;
    }
    if (dots.binding) {
        tb.SetBinding(wuxc::TextBlock::TextProperty(), dots.binding);
    } else {
        tb.ClearValue(wuxc::TextBlock::TextProperty());
    }
    if (!dots.foreground ||
        dots.foreground == wux::DependencyProperty::UnsetValue()) {
        tb.ClearValue(wuxc::TextBlock::ForegroundProperty());
    } else {
        tb.SetValue(wuxc::TextBlock::ForegroundProperty(), dots.foreground);
    }
}

void PaintDay(wuxc::CalendarViewDayItem const& item, bool clear) {
    wuxc::TextBlock lunar{nullptr}, number{nullptr};
    int count = wuxm::VisualTreeHelper::GetChildrenCount(item);
    for (int i = 0; i < count; i++) {
        auto tb =
            wuxm::VisualTreeHelper::GetChild(item, i).try_as<wuxc::TextBlock>();
        if (!tb) {
            continue;
        }
        if (tb.Name() == L"LunarTextBlock") {
            lunar = tb;
        } else if (!number) {
            number = tb;
        }
    }
    if (!lunar) {
        return;
    }
    void* id = Identity(lunar);
    int y, m, d, n = 0;
    if (!clear && LocalDateOf(item.Date(), y, m, d)) {
        n = std::min(EventCountOn(y, m, d), 3);
    }
    auto it = t_dayDots.find(id);
    if (n == 0) {
        if (it != t_dayDots.end()) {
            ClearDayDots(id, it->second);
            t_dayDots.erase(it);
        }
        return;
    }
    if (it == t_dayDots.end()) {
        if (!lunar.Text().empty()) {
            return;  // Showing a lunar date: leave it.
        }
        DayDots dots;
        dots.text = winrt::make_weak(lunar);
        if (auto expr = lunar.ReadLocalValue(wuxc::TextBlock::TextProperty())
                            .try_as<wuxd::BindingExpression>()) {
            dots.binding = expr.ParentBinding();
        }
        dots.foreground =
            lunar.ReadLocalValue(wuxc::TextBlock::ForegroundProperty());
        // Windows sets this line's text again after the day is drawn (its
        // later drawing steps): put the dots back each time.
        dots.textToken = lunar.RegisterPropertyChangedCallback(
            wuxc::TextBlock::TextProperty(),
            [id](wux::DependencyObject const& sender,
                 wux::DependencyProperty const&) {
                auto it = t_dayDots.find(id);
                if (it == t_dayDots.end()) {
                    return;
                }
                auto tb = sender.as<wuxc::TextBlock>();
                if (tb.Text() != it->second.want) {
                    auto weak = winrt::make_weak(tb);
                    tb.Dispatcher().RunAsync(
                        wuc::CoreDispatcherPriority::Low, [weak, id]() {
                            auto it = t_dayDots.find(id);
                            auto tb = weak.get();
                            if (tb && it != t_dayDots.end() &&
                                tb.Text() != it->second.want) {
                                tb.Text(it->second.want);
                            }
                        });
                }
            });
        it = t_dayDots.emplace(id, dots).first;
    }
    // Accent dots; on today's filled accent circle, the number's color.
    SYSTEMTIME now;
    GetLocalTime(&now);
    bool today = y == now.wYear && m == now.wMonth && d == now.wDay;
    wuxm::Brush brush{nullptr};
    if (today && number) {
        // Follows the number's color as Windows changes it (selected,
        // hovered); a copy taken once could end up the circle's own color.
        wuxd::Binding follow;
        follow.Source(number);
        follow.Path(wux::PropertyPath(L"Foreground"));
        lunar.SetBinding(wuxc::TextBlock::ForegroundProperty(), follow);
    } else {
        winrt::Windows::UI::ViewManagement::UISettings ui;
        brush = wuxm::SolidColorBrush(ui.GetColorValue(
            item.ActualTheme() == wux::ElementTheme::Light
                ? winrt::Windows::UI::ViewManagement::UIColorType::AccentDark1
                : winrt::Windows::UI::ViewManagement::UIColorType::
                      AccentLight2));
    }
    std::wstring text;
    for (int i = 0; i < n; i++) {
        if (i) {
            text += L"\u200A";  // Hair space between dots.
        }
        text += L"\u25CF";  // Solid circle: bigger than a bullet.
    }
    it->second.want = text;
    if (lunar.Text() != text) {
        lunar.Text(text);
    }
    if (brush) {
        lunar.Foreground(brush);
    }
}

void PaintAllDays(wuxc::CalendarView const& cv, bool clear) {
    std::vector<wux::DependencyObject> stack{cv};
    int budget = 6000;
    while (!stack.empty() && budget-- > 0) {
        auto node = stack.back();
        stack.pop_back();
        if (auto day = node.try_as<wuxc::CalendarViewDayItem>()) {
            try {
                PaintDay(day, clear);
            } catch (...) {
            }
            continue;
        }
        int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
        for (int i = count - 1; i >= 0; i--) {
            stack.push_back(wuxm::VisualTreeHelper::GetChild(node, i));
        }
    }
}

wuxc::FontIcon SmallGlyph(const wchar_t* glyph, double size) {
    wuxc::FontIcon icon;
    icon.FontFamily(wuxm::FontFamily(L"Segoe Fluent Icons, Segoe MDL2 Assets"));
    icon.Glyph(glyph);
    icon.FontSize(size);
    return icon;
}

void FillEventsFlyout(wuxc::StackPanel const& root,
                      int y,
                      int m,
                      int d,
                      winrt::weak_ref<wuxc::CalendarView> weakCv,
                      uint32_t editId = 0);

void AddEvent(wuxc::StackPanel const& root,
              int y,
              int m,
              int d,
              winrt::weak_ref<wuxc::CalendarView> weakCv,
              wuxc::TextBox const& box,
              wuxc::TimePicker const& picker,
              wuxc::ComboBox const& remind,
              uint32_t editId) {
    std::wstring title(box.Text());
    for (auto& c : title) {
        if (c == L'\t' || c == L'\n' || c == L'\r') {
            c = L' ';
        }
    }
    size_t a = title.find_first_not_of(L' ');
    size_t b = title.find_last_not_of(L' ');
    if (a == std::wstring::npos) {
        return;
    }
    title = title.substr(a, b - a + 1);
    CalEvent e;
    if (editId) {
        e.id = editId;
    } else {
        for (auto& o : g_events) {
            e.id = std::max(e.id, o.id);
        }
        e.id++;
    }
    e.y = y;
    e.m = m;
    e.d = d;
    e.title = title;
    if (auto t = picker.SelectedTime()) {
        e.minutes =
            (int)(std::chrono::duration_cast<std::chrono::minutes>(t.Value())
                      .count() %
                  (24 * 60));
        e.remind = std::clamp(remind.SelectedIndex(), 0, kRemindCount - 1);
    }
    auto old = std::find_if(g_events.begin(), g_events.end(),
                            [&](auto& o) { return editId && o.id == editId; });
    if (old != g_events.end()) {
        *old = e;  // Edited: same place, same id.
    } else {
        g_events.push_back(e);
    }
    SaveEvents();
    if (auto cv = weakCv.get()) {
        PaintAllDays(cv, false);
    }
    FillEventsFlyout(root, y, m, d, weakCv);
}

void FillEventsFlyout(wuxc::StackPanel const& root,
                      int y,
                      int m,
                      int d,
                      winrt::weak_ref<wuxc::CalendarView> weakCv,
                      uint32_t editId) {
    root.Children().Clear();

    wuxc::TextBlock header;
    header.Text(EventDateText(y, m, d));
    header.FontSize(14);
    header.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
    root.Children().Append(header);

    std::vector<CalEvent> today;
    for (auto& e : g_events) {
        if (e.y == y && e.m == m && e.d == d) {
            today.push_back(e);
        }
    }
    std::stable_sort(today.begin(), today.end(),
                     [](auto& a, auto& b) { return a.minutes < b.minutes; });

    wuxc::StackPanel list;
    list.Spacing(2);
    if (today.empty()) {
        wuxc::TextBlock none;
        none.Text(L"No events");
        none.FontSize(13);
        none.Opacity(0.7);
        list.Children().Append(none);
    }
    for (auto& e : today) {
        wuxc::Grid row;
        row.ColumnSpacing(8);
        wuxc::ColumnDefinition c0, c1;
        c0.Width(wux::GridLengthHelper::FromValueAndType(
            1, wux::GridUnitType::Star));
        c1.Width(wux::GridLengthHelper::Auto());
        row.ColumnDefinitions().Append(c0);
        row.ColumnDefinitions().Append(c1);

        wuxc::StackPanel texts;
        texts.VerticalAlignment(wux::VerticalAlignment::Center);
        wuxc::TextBlock title;
        title.Text(e.title);
        title.FontSize(14);
        title.TextWrapping(wux::TextWrapping::Wrap);
        texts.Children().Append(title);
        if (e.minutes >= 0) {
            std::wstring sub = EventTimeText(e.minutes);
            if (kRemind[e.remind].before >= 0) {
                sub += L" · ";
                sub += kRemind[e.remind].label;
            }
            wuxc::TextBlock info;
            info.Text(sub);
            info.FontSize(12);
            info.Opacity(0.7);
            texts.Children().Append(info);
        }
        row.Children().Append(texts);
        if (e.id == editId) {
            texts.Opacity(0.5);  // The one being edited.
        }

        auto iconButton = [](const wchar_t* glyph, const wchar_t* tip) {
            wuxc::Button b;
            b.Content(SmallGlyph(glyph, 12));
            b.Padding({8, 6, 8, 6});
            b.VerticalAlignment(wux::VerticalAlignment::Center);
            b.Background(wuxm::SolidColorBrush(
                winrt::Windows::UI::Colors::Transparent()));
            b.BorderThickness({0, 0, 0, 0});
            wuxc::ToolTipService::SetToolTip(b, winrt::box_value(tip));
            wux::Automation::AutomationProperties::SetName(b, tip);
            return b;
        };
        wuxc::StackPanel buttons;
        buttons.Orientation(wuxc::Orientation::Horizontal);
        buttons.VerticalAlignment(wux::VerticalAlignment::Center);
        wuxc::Grid::SetColumn(buttons, 1);
        auto edit = iconButton(L"\uE70F", L"Edit");
        {
            uint32_t eid = e.id;
            winrt::weak_ref<wuxc::StackPanel> wr = winrt::make_weak(root);
            edit.Click([eid, y, m, d, wr, weakCv](wf::IInspectable const&,
                                                  wux::RoutedEventArgs const&) {
                try {
                    if (auto r = wr.get()) {
                        FillEventsFlyout(r, y, m, d, weakCv, eid);
                    }
                } catch (...) {
                    Wh_Log(L"Edit event error %08X", winrt::to_hresult());
                }
            });
        }
        buttons.Children().Append(edit);

        wuxc::Button del;
        del.Content(SmallGlyph(L"", 12));
        del.Padding({8, 6, 8, 6});
        del.VerticalAlignment(wux::VerticalAlignment::Center);
        del.Background(
            wuxm::SolidColorBrush(winrt::Windows::UI::Colors::Transparent()));
        del.BorderThickness({0, 0, 0, 0});
        wuxc::ToolTipService::SetToolTip(del, winrt::box_value(L"Delete"));
        wux::Automation::AutomationProperties::SetName(del, L"Delete event");
        uint32_t id = e.id;
        winrt::weak_ref<wuxc::StackPanel> weakRoot = winrt::make_weak(root);
        del.Click([id, y, m, d, weakRoot, weakCv](wf::IInspectable const&,
                                                  wux::RoutedEventArgs const&) {
            try {
                std::erase_if(g_events, [id](auto& o) { return o.id == id; });
                SaveEvents();
                if (auto cv = weakCv.get()) {
                    PaintAllDays(cv, false);
                }
                if (auto r = weakRoot.get()) {
                    FillEventsFlyout(r, y, m, d, weakCv);
                }
            } catch (...) {
                Wh_Log(L"Delete event error %08X", winrt::to_hresult());
            }
        });
        buttons.Children().Append(del);
        row.Children().Append(buttons);
        list.Children().Append(row);
    }
    root.Children().Append(list);

    // Add: title, optional time, reminder (once a time is picked).
    wuxc::TextBox box;
    box.PlaceholderText(L"Add an event");
    box.Margin({0, 4, 0, 0});
    root.Children().Append(box);

    wuxc::TimePicker picker;
    picker.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
    try {
        picker.SelectedTime(nullptr);  // Optional: no time until one is picked.
    } catch (...) {
        Wh_Log(L"Events popup: time picker can't be empty (%08X)",
               winrt::to_hresult());
    }
    root.Children().Append(picker);

    wuxc::ComboBox remind;
    remind.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
    for (auto& r : kRemind) {
        remind.Items().Append(winrt::box_value(r.label));
    }
    remind.SelectedIndex(1);  // At time.
    remind.IsEnabled(false);
    wux::Automation::AutomationProperties::SetName(remind, L"Reminder");
    root.Children().Append(remind);
    winrt::weak_ref<wuxc::ComboBox> weakRemind = winrt::make_weak(remind);
    picker.SelectedTimeChanged(
        [weakRemind](wuxc::TimePicker const& p,
                     wuxc::TimePickerSelectedValueChangedEventArgs const&) {
            if (auto r = weakRemind.get()) {
                r.IsEnabled(p.SelectedTime() != nullptr);
            }
        });

    const CalEvent* editing = nullptr;
    for (auto& o : g_events) {
        if (editId && o.id == editId) {
            editing = &o;
        }
    }
    if (editing) {
        box.Text(editing->title);
        box.PlaceholderText(L"Event name");
        if (editing->minutes >= 0) {
            try {
                picker.SelectedTime(
                    winrt::box_value(
                        wf::TimeSpan(std::chrono::minutes(editing->minutes)))
                        .as<wf::IReference<wf::TimeSpan>>());
            } catch (...) {
                picker.Time(
                    wf::TimeSpan(std::chrono::minutes(editing->minutes)));
            }
            remind.IsEnabled(true);
            remind.SelectedIndex(editing->remind);
        }
    } else {
        editId = 0;  // Gone meanwhile: add instead.
    }

    wuxc::StackPanel actions;
    actions.Orientation(wuxc::Orientation::Horizontal);
    actions.HorizontalAlignment(wux::HorizontalAlignment::Right);
    actions.Spacing(8);
    if (editId) {
        wuxc::Button cancel;
        cancel.Content(winrt::box_value(L"Cancel"));
        winrt::weak_ref<wuxc::StackPanel> wr = winrt::make_weak(root);
        cancel.Click([y, m, d, wr, weakCv](wf::IInspectable const&,
                                           wux::RoutedEventArgs const&) {
            try {
                if (auto r = wr.get()) {
                    FillEventsFlyout(r, y, m, d, weakCv);
                }
            } catch (...) {
            }
        });
        actions.Children().Append(cancel);
    }
    wuxc::Button add;
    add.Content(winrt::box_value(editId ? L"Save" : L"Add"));
    try {
        if (auto style = wux::Application::Current().Resources().TryLookup(
                winrt::box_value(L"AccentButtonStyle"))) {
            add.Style(style.as<wux::Style>());
        }
    } catch (...) {
    }
    actions.Children().Append(add);
    root.Children().Append(actions);
    if (editId) {
        box.Loaded(
            [](wf::IInspectable const& sender, wux::RoutedEventArgs const&) {
                try {
                    auto b = sender.as<wuxc::TextBox>();
                    b.Focus(wux::FocusState::Programmatic);
                    b.SelectAll();
                } catch (...) {
                }
            });
    }

    winrt::weak_ref<wuxc::StackPanel> weakRoot = winrt::make_weak(root);
    auto weakBox = winrt::make_weak(box);
    auto weakPicker = winrt::make_weak(picker);
    auto doAdd = [y, m, d, weakRoot, weakCv, weakBox, weakPicker, weakRemind,
                  editId]() {
        try {
            auto r = weakRoot.get();
            auto b = weakBox.get();
            auto p = weakPicker.get();
            auto c = weakRemind.get();
            if (r && b && p && c) {
                AddEvent(r, y, m, d, weakCv, b, p, c, editId);
            }
        } catch (...) {
            Wh_Log(L"Add event error %08X", winrt::to_hresult());
        }
    };
    add.Click([doAdd](wf::IInspectable const&, wux::RoutedEventArgs const&) {
        doAdd();
    });
    box.KeyDown(
        [doAdd](wf::IInspectable const&, wuxi::KeyRoutedEventArgs const& e) {
            if (e.Key() == winrt::Windows::System::VirtualKey::Enter) {
                e.Handled(true);
                doAdd();
            }
        });
}

void ShowEventsFlyout(wuxc::CalendarViewDayItem const& item,
                      wuxc::CalendarView const& cv,
                      PanelExtras& extras) {
    int y, m, d;
    if (!LocalDateOf(item.Date(), y, m, d)) {
        return;
    }
    const wchar_t* step = L"content";
    try {
        wuxc::StackPanel root;
        root.Width(272);
        root.Spacing(8);
        FillEventsFlyout(root, y, m, d, winrt::make_weak(cv));
        step = L"flyout";
        // One popup at a time: a click on another date moves it there.
        if (auto old = extras.flyout.get()) {
            old.Hide();
        }
        wuxc::Flyout flyout;
        flyout.Content(root);
        // Clicks on the calendar go through to it while the popup closes,
        // so the clicked date is picked (and gets its own popup) at once.
        flyout.OverlayInputPassThroughElement(cv);
        // The calendar sits at the bottom of the screen: open above.
        flyout.Placement(wuxc::Primitives::FlyoutPlacementMode::Top);
        // Windows' panel isn't the window's main content: a popup needs to
        // be told which content it belongs to, or opening fails.
        try {
            if (auto xr = item.XamlRoot()) {
                flyout.XamlRoot(xr);
            }
        } catch (...) {
        }
        extras.flyout = winrt::make_weak(flyout);
        step = L"show on date";
        try {
            flyout.ShowAt(item);
        } catch (...) {
            Wh_Log(L"Events popup: on date failed (%08X), on calendar",
                   winrt::to_hresult());
            step = L"show on calendar";
            flyout.ShowAt(cv);
        }
    } catch (...) {
        Wh_Log(L"Events popup failed at %s: %08X", step, winrt::to_hresult());
    }
}

void AttachCalendarEvents(wux::FrameworkElement const& panel,
                          PanelExtras& extras) {
    if (!g_settings.events || extras.calView.get()) {
        return;
    }
    uint64_t now = GetTickCount64();
    if (now - extras.calSearch < 1000) {
        return;
    }
    extras.calSearch = now;
    static int misses = 0;
    auto calendar = FindCalendar(panel);
    if (!calendar) {
        if (misses++ < 3) {
            Wh_Log(L"Calendar events: calendar not found");
        }
        return;
    }
    auto cv =
        FindByClass(calendar, L"Windows.UI.Xaml.Controls.CalendarView", 6000)
            .try_as<wuxc::CalendarView>();
    if (!cv) {
        if (misses++ < 3) {
            Wh_Log(L"Calendar events: calendar control not found");
        }
        return;
    }
    LoadEvents();
    extras.calView = winrt::make_weak(cv);
    extras.dayToken = cv.CalendarViewDayItemChanging(
        [](wuxc::CalendarView const&,
           wuxc::CalendarViewDayItemChangingEventArgs const& a) {
            try {
                if (a.Phase() == 0 && g_settings.events) {
                    PaintDay(a.Item(), false);
                }
            } catch (...) {
            }
        });
    winrt::weak_ref<wuxc::CalendarView> weakCv = winrt::make_weak(cv);
    winrt::weak_ref<wux::FrameworkElement> weakPanel = winrt::make_weak(panel);
    extras.tapHandler = winrt::box_value(wuxi::PointerEventHandler(
        [weakCv, weakPanel](wf::IInspectable const&,
                            wuxi::PointerRoutedEventArgs const& e) {
            try {
                auto cv = weakCv.get();
                auto p = weakPanel.get();
                if (!cv || !p) {
                    return;
                }
                auto point = e.GetCurrentPoint(cv);
                if (point.Properties().PointerUpdateKind() !=
                    winrt::Windows::UI::Input::PointerUpdateKind::
                        LeftButtonReleased) {
                    return;
                }
                auto node = e.OriginalSource().try_as<wux::DependencyObject>();
                for (int i = 0; node && i < 24; i++) {
                    if (auto day = node.try_as<wuxc::CalendarViewDayItem>()) {
                        for (auto& ex : t_panelExtras) {
                            if (ex.panel.get() == p) {
                                ShowEventsFlyout(day, cv, ex);
                                break;
                            }
                        }
                        return;
                    }
                    if (node == cv) {
                        return;
                    }
                    node = wuxm::VisualTreeHelper::GetParent(node);
                }
            } catch (...) {
                Wh_Log(L"Calendar tap error %08X", winrt::to_hresult());
            }
        }));
    cv.AddHandler(wux::UIElement::PointerReleasedEvent(), extras.tapHandler,
                  true);
    // Days Windows made before the mod hooked in (e.g. after the
    // notification center restarts, the calendar's first days come before
    // the mod finds it) never raise the change event: paint whatever is on
    // screen whenever the calendar lays out (at most twice a second; when
    // nothing changes there's no layout).
    extras.calLayoutToken = cv.LayoutUpdated(
        [weakCv, weakPanel](wf::IInspectable const&, wf::IInspectable const&) {
            try {
                auto cv = weakCv.get();
                auto p = weakPanel.get();
                if (!cv || !p || !g_settings.events) {
                    return;
                }
                for (auto& ex : t_panelExtras) {
                    if (ex.panel.get() == p) {
                        uint64_t now = GetTickCount64();
                        if (now - ex.lastPaint >= 500) {
                            ex.lastPaint = now;
                            PaintAllDays(cv, false);
                        }
                        break;
                    }
                }
            } catch (...) {
            }
        });
    PaintAllDays(cv, false);
    // Reminders this app scheduled itself before (older versions): gone,
    // Explorer schedules them now.
    static bool cleaned = false;
    if (!cleaned) {
        cleaned = true;
        UnscheduleOwnEvents();
        BumpEventsRevision();
    }
    Wh_Log(L"Calendar events on (%zu events)", g_events.size());
}

void DetachCalendarEvents(PanelExtras& extras) {
    if (auto fl = extras.flyout.get()) {
        try {
            fl.Hide();
        } catch (...) {
        }
    }
    if (auto cv = extras.calView.get()) {
        try {
            cv.CalendarViewDayItemChanging(extras.dayToken);
            if (extras.calLayoutToken) {
                cv.LayoutUpdated(extras.calLayoutToken);
            }
            if (extras.tapHandler) {
                cv.RemoveHandler(wux::UIElement::PointerReleasedEvent(),
                                 extras.tapHandler);
            }
            PaintAllDays(cv, true);
        } catch (...) {
        }
    }
    for (auto& [id, dots] : t_dayDots) {
        try {
            ClearDayDots(id, dots);
        } catch (...) {
        }
    }
    t_dayDots.clear();
    extras.calView = nullptr;
    extras.dayToken = {};
    extras.calLayoutToken = {};
    extras.tapHandler = nullptr;
}

void ApplyPanelExtras(wuxc::ListViewBase const& list) {
    auto panel = FindPanel(list);
    if (!panel) {
        return;
    }
    PanelExtras* extras = nullptr;
    for (auto& e : t_panelExtras) {
        if (auto p = e.panel.get(); p && p == panel) {
            extras = &e;
        }
    }
    if (!extras) {
        t_panelExtras.push_back({winrt::make_weak(panel)});
        extras = &t_panelExtras.back();
    }

    if (panel.Shadow()) {
        if (!extras->shadowCleared) {
            extras->shadow = panel.Shadow();
            extras->translation = panel.Translation();
            extras->shadowCleared = true;
            Wh_Log(L"Panel shadow removed");
        }
        panel.Shadow(nullptr);
        auto t = panel.Translation();
        t.z = 0;
        panel.Translation(t);
    }

    MoveBanner(panel, *extras);
    try {
        AddSettingsGear(panel, *extras);
    } catch (...) {
    }
    try {
        AttachCalendarEvents(panel, *extras);
    } catch (...) {
        Wh_Log(L"Calendar events error %08X", winrt::to_hresult());
    }
}

void RestorePanelExtras() {
    for (auto& e : t_panelExtras) {
        auto panel = e.panel.get();
        if (!panel) {
            continue;
        }
        if (e.shadowCleared) {
            panel.Shadow(e.shadow);
            panel.Translation(e.translation);
        }
        RestoreBanner(e);
        try {
            RemoveSettingsGear(e);
        } catch (...) {
        }
        DetachCalendarEvents(e);
        if (e.sized) {
            panel.ClearValue(wux::FrameworkElement::MaxHeightProperty());
            panel.ClearValue(
                wux::FrameworkElement::VerticalAlignmentProperty());
        }
    }
    t_panelExtras.clear();
}

void MakePanelTransparent(wuxc::ListViewBase const& list) {
    ClearBackground(list);
    wux::DependencyObject up = list;
    for (int i = 0; i < 30 && up; i++) {
        up = wuxm::VisualTreeHelper::GetParent(up);
        auto fe = up ? up.try_as<wux::FrameworkElement>() : nullptr;
        if (!fe) {
            continue;
        }
        ClearBackground(fe);
        if (fe.Name() != L"NotificationCenterGrid") {
            continue;
        }
        if (auto grid = fe.try_as<wuxc::Grid>()) {
            grid.BorderThickness({0, 0, 0, 0});
        }
        ClearPanelLayers(fe, list);
        int count = wuxm::VisualTreeHelper::GetChildrenCount(fe);
        for (int c = 0; c < count; c++) {
            auto child = wuxm::VisualTreeHelper::GetChild(fe, c)
                             .try_as<wux::FrameworkElement>();
            auto border = child ? child.try_as<wuxc::Border>() : nullptr;
            if ((border && !border.Child()) ||
                (child &&
                 child.try_as<winrt::Windows::UI::Xaml::Shapes::Shape>())) {
                ClearBackground(child);
            }
        }
        return;
    }
}

void RestorePanels() {
    for (auto& c : t_clearedBorders) {
        if (auto e = c.element.get()) {
            e.ClearValue(c.property);
        }
    }
    t_clearedBorders.clear();
    t_panelBrush = nullptr;
    t_calendarBrush = nullptr;
    for (auto& [brush, opacity] : t_fadedBrushes) {
        brush.Opacity(opacity);
    }
    t_fadedBrushes.clear();
    for (auto& c : t_clearedBackgrounds) {
        if (auto e = c.element.get()) {
            e.ClearValue(c.property);
            if (e.Name() == L"NotificationCenterGrid") {
                e.ClearValue(wuxc::Grid::BorderThicknessProperty());
            }
        }
    }
    t_clearedBackgrounds.clear();
}

void BlockMiddleClick();

void MakeFlat(wuxc::ListViewBase const& list) {
    MakePanelTransparent(list);
    std::erase_if(t_flatLists, [](auto const& f) { return !f->IsAlive(); });
    for (auto& f : t_flatLists) {
        if (f->IsFor(list)) {
            return;
        }
    }
    auto flat = std::make_shared<FlatList>(list);
    t_flatLists.push_back(flat);
    flat->Attach();
    BlockMiddleClick();
}

// Middle-clicking a notification dismisses it (Windows' own behaviour); the
// mod turns that off by dropping middle-button input over the list before
// XAML sees it.
bool IsMiddleButtonMessage(UINT msg, WPARAM wParam) {
    switch (msg) {
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MBUTTONDBLCLK:
            return true;
        case WM_POINTERDOWN:
        case WM_POINTERUP:
        case WM_POINTERUPDATE: {
            POINTER_INFO info{};
            if (!GetPointerInfo(GET_POINTERID_WPARAM(wParam), &info)) {
                return false;
            }
            return info.ButtonChangeType == POINTER_CHANGE_THIRDBUTTON_DOWN ||
                   info.ButtonChangeType == POINTER_CHANGE_THIRDBUTTON_UP;
        }
    }
    return false;
}

LRESULT CALLBACK MiddleClickSubclassProc(HWND hWnd,
                                         UINT msg,
                                         WPARAM wParam,
                                         LPARAM lParam,
                                         UINT_PTR,
                                         DWORD_PTR) {
    if (IsMiddleButtonMessage(msg, wParam)) {
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (msg >= WM_POINTERUPDATE && msg <= WM_POINTERUP) {
            ScreenToClient(hWnd, &pt);  // Pointer messages: screen coords.
        }
        double scale = GetDpiForWindow(hWnd) / 96.0;
        wf::Point dip{(float)(pt.x / scale), (float)(pt.y / scale)};
        try {
            for (auto& f : t_flatLists) {
                if (f->Covers(dip)) {
                    return 0;
                }
            }
        } catch (...) {
        }
    }
    return DefSubclassProc(hWnd, msg, wParam, lParam);
}

std::vector<HWND> GetCoreWnds();
thread_local HWND t_middleClickWnd = nullptr;

void BlockMiddleClick() {
    if (t_middleClickWnd) {
        return;
    }
    for (HWND hWnd : GetCoreWnds()) {
        if (GetWindowThreadProcessId(hWnd, nullptr) == GetCurrentThreadId() &&
            SetWindowSubclass(hWnd, MiddleClickSubclassProc, 0, 0)) {
            t_middleClickWnd = hWnd;
            return;
        }
    }
}

void UnblockMiddleClick() {
    if (t_middleClickWnd) {
        RemoveWindowSubclass(t_middleClickWnd, MiddleClickSubclassProc, 0);
        t_middleClickWnd = nullptr;
    }
}

void RestoreFlatLists() {
    for (auto& f : t_flatLists) {
        try {
            f->Detach();
        } catch (...) {
            Wh_Log(L"Detach error %08X", winrt::to_hresult());
        }
    }
    t_flatLists.clear();
}

////////////////////////////////////////////////////////////////////////////////

void OnElementAdded(wf::IInspectable const& element, PCWSTR type) {
    if (g_settings.hideFocus &&
        wcscmp(type, L"ActionCenter.FocusSessionControl") == 0) {
        if (auto fe = element.try_as<wux::FrameworkElement>()) {
            HideFocus(fe);
        }
    } else if (wcscmp(type, L"ActionCenter.NotificationListView") == 0) {
        if (auto list = element.try_as<wuxc::ListViewBase>()) {
            MakeFlat(list);
        }
    }
}

void CleanupForCurrentThread() {
    UnblockMiddleClick();
    RemoveFocusGuard();
    RestoreFlatLists();
    RestorePanels();
    RestorePanelExtras();
    RestoreFocus();
}

////////////////////////////////////////////////////////////////////////////////
// XAML diagnostics (TAP) plumbing, adapted from Windhawk's styler mods.

class VisualTreeWatcher : public winrt::implements<VisualTreeWatcher,
                                                   IVisualTreeServiceCallback2,
                                                   winrt::non_agile> {
   public:
    explicit VisualTreeWatcher(winrt::com_ptr<IUnknown> site)
        : m_diag(site.as<IXamlDiagnostics>()) {
        // Releasing the diagnostics' element references (test hooks) is
        // deliberately not done: a released element can't be looked up again,
        // which broke the mod after a reload or settings change.
        // Advising from this thread can hang, so use a new thread.
        HANDLE thread = CreateThread(
            nullptr, 0,
            [](LPVOID param) -> DWORD {
                auto watcher = reinterpret_cast<VisualTreeWatcher*>(param);
                auto service = watcher->m_diag.as<IVisualTreeService3>();
                g_reportCompositionDiagAsDisabled = true;
                HRESULT hr = service->AdviseVisualTreeChange(watcher);
                g_reportCompositionDiagAsDisabled = false;
                watcher->Release();
                if (FAILED(hr)) {
                    Wh_Log(L"AdviseVisualTreeChange error %08X", hr);
                }
                return 0;
            },
            this, 0, nullptr);
        if (thread) {
            AddRef();
            CloseHandle(thread);
        }
    }

    void Unadvise() {
        HRESULT hr =
            m_diag.as<IVisualTreeService3>()->UnadviseVisualTreeChange(this);
        if (FAILED(hr)) {
            Wh_Log(L"UnadviseVisualTreeChange error %08X", hr);
        }
    }

   private:
    HRESULT STDMETHODCALLTYPE
    OnVisualTreeChange(ParentChildRelation relation,
                       VisualElement element,
                       VisualMutationType mutationType) override try {
        bool interesting =
            mutationType == Add && element.Type &&
            (wcscmp(element.Type, L"ActionCenter.FocusSessionControl") == 0 ||
             wcscmp(element.Type, L"ActionCenter.NotificationListView") == 0);

        wf::IInspectable obj{nullptr};
        if (interesting) {
            HRESULT hr = m_diag->GetIInspectableFromHandle(
                element.Handle,
                reinterpret_cast<::IInspectable**>(winrt::put_abi(obj)));
            if (FAILED(hr)) {
                Wh_Log(L"Couldn't get %s: %08X", element.Type, hr);
                obj = nullptr;
            }
        }
        if (obj) {
            try {
                OnElementAdded(obj, element.Type);
            } catch (...) {
                Wh_Log(L"OnElementAdded error %08X", winrt::to_hresult());
            }
        }
        return S_OK;
    } catch (...) {
        return S_OK;  // Errors stop further notifications.
    }

    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle,
                                                    VisualElementState,
                                                    LPCWSTR) noexcept override {
        return S_OK;
    }

    winrt::com_ptr<IXamlDiagnostics> m_diag;
};

[[clang::no_destroy]] winrt::com_ptr<VisualTreeWatcher> g_visualTreeWatcher;
SRWLOCK g_visualTreeWatcherLock = SRWLOCK_INIT;

winrt::com_ptr<VisualTreeWatcher> ExchangeVisualTreeWatcher(
    winrt::com_ptr<VisualTreeWatcher> watcher) {
    AcquireSRWLockExclusive(&g_visualTreeWatcherLock);
    std::swap(g_visualTreeWatcher, watcher);
    ReleaseSRWLockExclusive(&g_visualTreeWatcherLock);
    return watcher;
}

// {9C3B6E2A-4F1D-4B8E-9A57-2D6C1E0F8B43}
static constexpr CLSID CLSID_WindhawkTAP = {
    0x9c3b6e2a,
    0x4f1d,
    0x4b8e,
    {0x9a, 0x57, 0x2d, 0x6c, 0x1e, 0x0f, 0x8b, 0x43}};

class WindhawkTAP
    : public winrt::implements<WindhawkTAP, IObjectWithSite, winrt::non_agile> {
   public:
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* pUnkSite) override try {
        if (auto previous = ExchangeVisualTreeWatcher(nullptr)) {
            previous->Unadvise();
        }
        m_site.copy_from(pUnkSite);
        if (m_site) {
            // Undo the reference InitializeXamlDiagnosticsEx took.
            FreeLibrary(GetCurrentModuleHandle());
            ExchangeVisualTreeWatcher(
                winrt::make_self<VisualTreeWatcher>(m_site));
        }
        return S_OK;
    } catch (...) {
        return winrt::to_hresult();
    }

    HRESULT STDMETHODCALLTYPE GetSite(REFIID riid,
                                      void** ppvSite) noexcept override {
        return m_site.as(riid, ppvSite);
    }

   private:
    winrt::com_ptr<IUnknown> m_site;
};

template <class T>
struct SimpleFactory
    : winrt::implements<SimpleFactory<T>, IClassFactory, winrt::non_agile> {
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter,
                                             REFIID riid,
                                             void** ppvObject) override try {
        if (pUnkOuter) {
            return CLASS_E_NOAGGREGATION;
        }
        *ppvObject = nullptr;
        return winrt::make<T>().as(riid, ppvObject);
    } catch (...) {
        return winrt::to_hresult();
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override {
        return S_OK;
    }
};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdll-attribute-on-redeclaration"

__declspec(dllexport) _Use_decl_annotations_ STDAPI
DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) try {
    if (rclsid == CLSID_WindhawkTAP) {
        *ppv = nullptr;
        return winrt::make<SimpleFactory<WindhawkTAP>>().as(riid, ppv);
    }
    return CLASS_E_CLASSNOTAVAILABLE;
} catch (...) {
    return winrt::to_hresult();
}

__declspec(dllexport) _Use_decl_annotations_ STDAPI DllCanUnloadNow() {
    return winrt::get_module_lock() ? S_FALSE : S_OK;
}

#pragma clang diagnostic pop

using PFN_INITIALIZE_XAML_DIAGNOSTICS_EX =
    decltype(&InitializeXamlDiagnosticsEx);

HRESULT InjectWindhawkTAP() noexcept {
    HMODULE module = GetCurrentModuleHandle();
    if (!module) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    WCHAR location[MAX_PATH];
    switch (GetModuleFileName(module, location, ARRAYSIZE(location))) {
        case 0:
        case ARRAYSIZE(location):
            return HRESULT_FROM_WIN32(GetLastError());
    }

    HMODULE wux = LoadLibraryEx(L"Windows.UI.Xaml.dll", nullptr,
                                LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!wux) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    auto ixde = reinterpret_cast<PFN_INITIALIZE_XAML_DIAGNOSTICS_EX>(
        GetProcAddress(wux, "InitializeXamlDiagnosticsEx"));
    if (!ixde) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    HRESULT hr;
    for (int i = 0; i < 10000; i++) {
        WCHAR connectionName[256];
        wsprintf(connectionName, L"VisualDiagConnection%d", i + 1);
        hr = ixde(connectionName, GetCurrentProcessId(), L"", location,
                  CLSID_WindhawkTAP, nullptr);
        if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) {
            break;
        }
    }
    return hr;
}

void InitializeTap() {
    if (g_initialized.exchange(true)) {
        return;
    }
    HRESULT hr = InjectWindhawkTAP();
    if (FAILED(hr)) {
        Wh_Log(L"InjectWindhawkTAP error %08X", hr);
    }
}

void UninitializeTap() {
    if (auto watcher = ExchangeVisualTreeWatcher(nullptr)) {
        watcher->Unadvise();
    }
    g_initialized = false;
}

////////////////////////////////////////////////////////////////////////////////
// Window thread helpers and hooks

using RunFromWindowThreadProc_t = void(WINAPI*)(PVOID parameter);

bool RunFromWindowThread(HWND hWnd,
                         RunFromWindowThreadProc_t proc,
                         PVOID procParam) {
    static const UINT msg =
        RegisterWindowMessage(L"Windhawk_RunFromWindowThread_" WH_MOD_ID);

    struct PARAM {
        RunFromWindowThreadProc_t proc;
        PVOID procParam;
    };

    DWORD threadId = GetWindowThreadProcessId(hWnd, nullptr);
    if (threadId == 0) {
        return false;
    }
    if (threadId == GetCurrentThreadId()) {
        proc(procParam);
        return true;
    }

    HHOOK hook = SetWindowsHookEx(
        WH_CALLWNDPROC,
        [](int nCode, WPARAM wParam, LPARAM lParam) -> LRESULT {
            if (nCode == HC_ACTION) {
                const CWPSTRUCT* cwp = (const CWPSTRUCT*)lParam;
                if (cwp->message == msg) {
                    PARAM* param = (PARAM*)cwp->lParam;
                    param->proc(param->procParam);
                }
            }
            return CallNextHookEx(nullptr, nCode, wParam, lParam);
        },
        nullptr, threadId);
    if (!hook) {
        return false;
    }

    PARAM param{proc, procParam};
    SendMessage(hWnd, msg, 0, (LPARAM)&param);
    UnhookWindowsHookEx(hook);
    return true;
}

std::vector<HWND> GetCoreWnds() {
    std::vector<HWND> hWnds;
    EnumWindows(
        [](HWND hWnd, LPARAM lParam) -> BOOL {
            DWORD pid = 0;
            if (!GetWindowThreadProcessId(hWnd, &pid) ||
                pid != GetCurrentProcessId()) {
                return TRUE;
            }
            WCHAR cls[32];
            if (GetClassName(hWnd, cls, ARRAYSIZE(cls)) &&
                _wcsicmp(cls, L"Windows.UI.Core.CoreWindow") == 0) {
                ((std::vector<HWND>*)lParam)->push_back(hWnd);
            }
            return TRUE;
        },
        (LPARAM)&hWnds);
    return hWnds;
}

void OnWindowCreated(LPCWSTR lpClassName) {
    if (((ULONG_PTR)lpClassName & ~(ULONG_PTR)0xFFFF) != 0 &&
        _wcsicmp(lpClassName, L"Windows.UI.Core.CoreWindow") == 0) {
        Wh_Log(L"Core window created");
        InitializeTap();
    }
}

using CreateWindowInBand_t = HWND(WINAPI*)(DWORD,
                                           LPCWSTR,
                                           LPCWSTR,
                                           DWORD,
                                           int,
                                           int,
                                           int,
                                           int,
                                           HWND,
                                           HMENU,
                                           HINSTANCE,
                                           PVOID,
                                           DWORD);
CreateWindowInBand_t CreateWindowInBand_Original;
HWND WINAPI CreateWindowInBand_Hook(DWORD dwExStyle,
                                    LPCWSTR lpClassName,
                                    LPCWSTR lpWindowName,
                                    DWORD dwStyle,
                                    int X,
                                    int Y,
                                    int nWidth,
                                    int nHeight,
                                    HWND hWndParent,
                                    HMENU hMenu,
                                    HINSTANCE hInstance,
                                    PVOID lpParam,
                                    DWORD dwBand) {
    HWND hWnd = CreateWindowInBand_Original(
        dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight,
        hWndParent, hMenu, hInstance, lpParam, dwBand);
    if (hWnd) {
        OnWindowCreated(lpClassName);
    }
    return hWnd;
}

using CreateWindowInBandEx_t = HWND(WINAPI*)(DWORD,
                                             LPCWSTR,
                                             LPCWSTR,
                                             DWORD,
                                             int,
                                             int,
                                             int,
                                             int,
                                             HWND,
                                             HMENU,
                                             HINSTANCE,
                                             PVOID,
                                             DWORD,
                                             DWORD);
CreateWindowInBandEx_t CreateWindowInBandEx_Original;
HWND WINAPI CreateWindowInBandEx_Hook(DWORD dwExStyle,
                                      LPCWSTR lpClassName,
                                      LPCWSTR lpWindowName,
                                      DWORD dwStyle,
                                      int X,
                                      int Y,
                                      int nWidth,
                                      int nHeight,
                                      HWND hWndParent,
                                      HMENU hMenu,
                                      HINSTANCE hInstance,
                                      PVOID lpParam,
                                      DWORD dwBand,
                                      DWORD dwTypeFlags) {
    HWND hWnd = CreateWindowInBandEx_Original(
        dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight,
        hWndParent, hMenu, hInstance, lpParam, dwBand, dwTypeFlags);
    if (hWnd) {
        OnWindowCreated(lpClassName);
    }
    return hWnd;
}

// Keeps XAML composition diagnostics off while advising (they aren't needed
// and aren't thread-safe). See the Notification Center Styler mod.
using RegOpenKeyExW_t = decltype(&RegOpenKeyExW);
RegOpenKeyExW_t RegOpenKeyExW_Original;
LSTATUS WINAPI RegOpenKeyExW_Hook(HKEY hKey,
                                  LPCWSTR lpSubKey,
                                  DWORD ulOptions,
                                  REGSAM samDesired,
                                  PHKEY phkResult) {
    LSTATUS result = RegOpenKeyExW_Original(hKey, lpSubKey, ulOptions,
                                            samDesired, phkResult);
    if (result == ERROR_SUCCESS || !g_reportCompositionDiagAsDisabled ||
        hKey != HKEY_LOCAL_MACHINE || !lpSubKey ||
        _wcsicmp(lpSubKey, L"Software\\Microsoft\\XAML\\Debug") != 0) {
        return result;
    }
    return RegOpenKeyExW_Original(HKEY_LOCAL_MACHINE, L"Software\\Microsoft",
                                  ulOptions, samDesired, phkResult);
}

using RegQueryValueExW_t = decltype(&RegQueryValueExW);
RegQueryValueExW_t RegQueryValueExW_Original;
LSTATUS WINAPI RegQueryValueExW_Hook(HKEY hKey,
                                     LPCWSTR lpValueName,
                                     LPDWORD lpReserved,
                                     LPDWORD lpType,
                                     LPBYTE lpData,
                                     LPDWORD lpcbData) {
    if (!g_reportCompositionDiagAsDisabled || !lpValueName ||
        _wcsicmp(lpValueName, L"DisableCompositionDiag") != 0) {
        return RegQueryValueExW_Original(hKey, lpValueName, lpReserved, lpType,
                                         lpData, lpcbData);
    }
    if (lpType) {
        *lpType = REG_DWORD;
    }
    if (lpData && (!lpcbData || *lpcbData < sizeof(DWORD))) {
        if (lpcbData) {
            *lpcbData = sizeof(DWORD);
        }
        return ERROR_MORE_DATA;
    }
    if (lpData) {
        *reinterpret_cast<DWORD*>(lpData) = 1;
    }
    if (lpcbData) {
        *lpcbData = sizeof(DWORD);
    }
    return ERROR_SUCCESS;
}

////////////////////////////////////////////////////////////////////////////////

void LoadSettings() {
    g_settings.hideFocus = GetSetting(L"hideFocus");
    g_settings.carousel = GetSetting(L"carousel");
    g_settings.events = GetSetting(L"events");
    g_settings.gap = std::clamp(GetSetting(L"gap"), 0, 64);
    Wh_Log(L"Focus %s, gap %d, flip through stacks %s, calendar events %s",
           g_settings.hideFocus ? L"hidden" : L"shown", g_settings.gap,
           g_settings.carousel ? L"on" : L"off",
           g_settings.events ? L"on" : L"off");
}

void CleanupAllThreads() {
    for (HWND hWnd : GetCoreWnds()) {
        RunFromWindowThread(
            hWnd, [](PVOID) { CleanupForCurrentThread(); }, nullptr);
    }
}

bool g_isExplorer = false;
HANDLE g_reminderStop = nullptr;
HANDLE g_reminderThread = nullptr;

// Explorer's part: registers "Windows Calendar" and keeps Windows' schedule
// of reminders in step with the saved events.
DWORD WINAPI ReminderThread(LPVOID) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    try {
        RegisterCalendarApp();
    } catch (...) {
        Wh_Log(L"Event reminders: register error %08X", winrt::to_hresult());
    }
    int seen = -1;
    do {
        int rev = Wh_GetIntValue(L"eventsRev", 0);
        if (rev != seen) {
            seen = rev;
            try {
                g_eventsLoaded = false;
                LoadEvents();
                UnscheduleEvents(nullptr);
                bool on = GetSetting(L"events") != 0;
                if (on) {
                    for (auto& e : g_events) {
                        ScheduleEvent(e);
                    }
                }
                Wh_Log(L"Event reminders: scheduled (%s, %zu events)",
                       on ? L"on" : L"off", g_events.size());
            } catch (...) {
                Wh_Log(L"Event reminders: error %08X", winrt::to_hresult());
            }
        }
    } while (WaitForSingleObject(g_reminderStop, 1000) == WAIT_TIMEOUT);
    winrt::uninit_apartment();
    return 0;
}

BOOL Wh_ModInit() {
    Wh_Log(L">");
    {
        WCHAR path[MAX_PATH];
        GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
        const wchar_t* name = wcsrchr(path, L'\\');
        g_isExplorer = !_wcsicmp(name ? name + 1 : path, L"explorer.exe");
    }
    if (g_isExplorer) {
        g_reminderStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_reminderThread =
            CreateThread(nullptr, 0, ReminderThread, nullptr, 0, nullptr);
        return TRUE;
    }
    LoadSettings();

    if (HMODULE user32 = LoadLibraryEx(L"user32.dll", nullptr,
                                       LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (void* p = (void*)GetProcAddress(user32, "CreateWindowInBand")) {
            Wh_SetFunctionHook(p, (void*)CreateWindowInBand_Hook,
                               (void**)&CreateWindowInBand_Original);
        }
        if (void* p = (void*)GetProcAddress(user32, "CreateWindowInBandEx")) {
            Wh_SetFunctionHook(p, (void*)CreateWindowInBandEx_Hook,
                               (void**)&CreateWindowInBandEx_Original);
        }
    }

    HMODULE kernelBase = GetModuleHandle(L"kernelbase.dll");
    Wh_SetFunctionHook((void*)GetProcAddress(kernelBase, "RegOpenKeyExW"),
                       (void*)RegOpenKeyExW_Hook,
                       (void**)&RegOpenKeyExW_Original);
    Wh_SetFunctionHook((void*)GetProcAddress(kernelBase, "RegQueryValueExW"),
                       (void*)RegQueryValueExW_Hook,
                       (void**)&RegQueryValueExW_Original);

    return TRUE;
}

// Windhawk reloads a mod without this whenever its stored values change; the
// reload restarted the notification center (closing a pop-up that had just
// come in, and making every open a slow first open). Nothing to do here: the
// mod's settings live in its panel and apply from there.
void Wh_ModSettingsChanged() {
    Wh_Log(L">");
}

void Wh_ModAfterInit() {
    Wh_Log(L">");
    if (g_isExplorer) {
        return;
    }
    if (GetCoreWnds().empty()) {
        return;  // Fresh start: the mod sets up as the windows are created.
    }

    // Loaded into a notification center that's already running (mod
    // installed or updated). Taking over its live list isn't reliable, so
    // restart it; Windows starts it again right away and the mod then loads
    // with it from the start.
    // Never while the panel is on screen (Windhawk often loads an update
    // into the process right as the panel opens, and the restart closed it):
    // wait until it's closed again.
    {  // Restart for a clean start.
        Wh_Log(
            L"Restarting ShellExperienceHost for a clean start (once closed)");
        HANDLE thread = CreateThread(
            nullptr, 0,
            [](LPVOID) -> DWORD {
                auto showing = []() {
                    for (HWND hwnd : GetCoreWnds()) {
                        BOOL cloaked = FALSE;
                        DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked,
                                              sizeof(cloaked));
                        if (IsWindowVisible(hwnd) && !cloaked) {
                            return true;
                        }
                    }
                    return false;
                };
                Sleep(300);
                while (showing()) {
                    Sleep(250);
                }
                TerminateProcess(GetCurrentProcess(), 0);
                return 0;
            },
            nullptr, 0, nullptr);
        if (thread) {
            CloseHandle(thread);
            return;
        }
    }

    InitializeTap();
}

void Wh_ModUninit() {
    Wh_Log(L">");
    if (g_isExplorer) {
        if (g_reminderThread) {
            SetEvent(g_reminderStop);
            WaitForSingleObject(g_reminderThread, 5000);
            CloseHandle(g_reminderThread);
            CloseHandle(g_reminderStop);
        }
        return;
    }
    UninitializeTap();
    CleanupAllThreads();
}
