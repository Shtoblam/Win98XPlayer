#include "ui/accessibility.hpp"
#include "ui/player_window.hpp"

#include <oleacc.h>
#include <oleauto.h>
#include <atomic>
#include <new>

namespace xpplayer::ui {
namespace {

bool valid(VARIANT child) {
    return child.vt == VT_I4 && child.lVal >= CHILDID_SELF &&
        child.lVal < static_cast<long>(Control::Count);
}

HRESULT childId(VARIANT* result, long id, VARTYPE type = VT_I4) {
    if (!result) return E_POINTER;
    VariantInit(result);
    result->vt = type;
    result->lVal = id;
    return S_OK;
}

HRESULT accessibleText(BSTR* result, std::wstring_view value) {
    if (value.empty()) return S_FALSE;
    *result = SysAllocStringLen(value.data(), static_cast<UINT>(value.size()));
    return *result ? S_OK : E_OUTOFMEMORY;
}

long role(Control control) {
    if (control == Control::None) return ROLE_SYSTEM_CLIENT;
    if (control == Control::Seek || control == Control::Volume) return ROLE_SYSTEM_SLIDER;
    if (layout::menuIndex(control) >= 0) return ROLE_SYSTEM_MENUITEM;
    if (control >= Control::Row1 && control <= Control::Row5) return ROLE_SYSTEM_LISTITEM;
    if (control == Control::Repeat || control == Control::Mute || control == Control::OpenQueue)
        return ROLE_SYSTEM_CHECKBUTTON;
    return ROLE_SYSTEM_PUSHBUTTON;
}

class AccessiblePlayer final : public IAccessible {
public:
    explicit AccessiblePlayer(PlayerWindow& window)
        : hwnd_(window.hwnd()), owner_(reinterpret_cast<LONG_PTR>(&window)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (id != IID_IUnknown && id != IID_IDispatch && id != IID_IAccessible) return E_NOINTERFACE;
        *object = static_cast<IAccessible*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count = --refs_;
        if (count == 0) delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* result) override {
        if (!result) return E_POINTER;
        *result = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo**) override { return DISP_E_BADINDEX; }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override {
        return DISP_E_UNKNOWNNAME;
    }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*,
                                     EXCEPINFO*, UINT*) override { return DISP_E_MEMBERNOTFOUND; }

    HRESULT STDMETHODCALLTYPE get_accParent(IDispatch** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (!window()) return CO_E_OBJNOTCONNECTED;
        return AccessibleObjectFromWindow(hwnd_, OBJID_WINDOW, IID_IDispatch,
                                          reinterpret_cast<void**>(result));
    }

    HRESULT STDMETHODCALLTYPE get_accChildCount(long* result) override {
        if (!result) return E_POINTER;
        *result = 0;
        if (!window()) return CO_E_OBJNOTCONNECTED;
        *result = static_cast<long>(Control::Count) - 1;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE get_accChild(VARIANT child, IDispatch** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        return valid(child) && child.lVal != CHILDID_SELF ? S_FALSE : E_INVALIDARG;
    }

    HRESULT STDMETHODCALLTYPE get_accName(VARIANT child, BSTR* result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (!valid(child)) return E_INVALIDARG;
        const auto* self = window();
        if (!self) return CO_E_OBJNOTCONNECTED;
        try {
            return accessibleText(result, self->controlName(static_cast<Control>(child.lVal)));
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
    }

    HRESULT STDMETHODCALLTYPE get_accValue(VARIANT child, BSTR* result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (!valid(child)) return E_INVALIDARG;
        const auto* self = window();
        if (!self) return CO_E_OBJNOTCONNECTED;
        try {
            return accessibleText(result, self->controlValue(static_cast<Control>(child.lVal)));
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
    }

    HRESULT STDMETHODCALLTYPE get_accDescription(VARIANT child, BSTR* result) override {
        return emptyText(child, result);
    }
    HRESULT STDMETHODCALLTYPE get_accRole(VARIANT child, VARIANT* result) override {
        if (!valid(child)) return E_INVALIDARG;
        return childId(result, role(static_cast<Control>(child.lVal)));
    }
    HRESULT STDMETHODCALLTYPE get_accState(VARIANT child, VARIANT* result) override {
        if (!valid(child)) return E_INVALIDARG;
        const auto* self = window();
        if (!self) return CO_E_OBJNOTCONNECTED;
        return childId(result, self->controlState(static_cast<Control>(child.lVal)));
    }
    HRESULT STDMETHODCALLTYPE get_accHelp(VARIANT child, BSTR* result) override {
        return emptyText(child, result);
    }
    HRESULT STDMETHODCALLTYPE get_accHelpTopic(BSTR* file, VARIANT child, long* topic) override {
        if (!topic) return E_POINTER;
        *topic = -1;
        return emptyText(child, file);
    }
    HRESULT STDMETHODCALLTYPE get_accKeyboardShortcut(VARIANT child, BSTR* result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (!valid(child)) return E_INVALIDARG;
        switch (static_cast<Control>(child.lVal)) {
            case Control::AddTracks: case Control::QueueAdd: return accessibleText(result, L"Ctrl+I");
            case Control::OpenQueue: case Control::CloseQueue: return accessibleText(result, L"Ctrl+L");
            case Control::QueueSave: return accessibleText(result, L"Ctrl+S");
            case Control::CancelImport: return accessibleText(result, L"Esc");
            default: return S_FALSE;
        }
    }

    HRESULT STDMETHODCALLTYPE get_accFocus(VARIANT* result) override {
        const auto* self = window();
        if (!self) return CO_E_OBJNOTCONNECTED;
        if (GetFocus() != hwnd_) return childId(result, 0, VT_EMPTY);
        return childId(result, static_cast<long>(self->focusControl()));
    }

    HRESULT STDMETHODCALLTYPE get_accSelection(VARIANT* result) override {
        const auto* self = window();
        if (!self) return CO_E_OBJNOTCONNECTED;
        for (auto id = static_cast<long>(Control::Row1); id <= static_cast<long>(Control::Row5); ++id)
            if (self->controlState(static_cast<Control>(id)) & STATE_SYSTEM_SELECTED) return childId(result, id);
        return childId(result, 0, VT_EMPTY);
    }

    HRESULT STDMETHODCALLTYPE get_accDefaultAction(VARIANT child, BSTR* result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (!valid(child)) return E_INVALIDARG;
        switch (role(static_cast<Control>(child.lVal))) {
            case ROLE_SYSTEM_MENUITEM: return accessibleText(result, L"Open");
            case ROLE_SYSTEM_LISTITEM: return accessibleText(result, L"Play");
            case ROLE_SYSTEM_CHECKBUTTON: return accessibleText(result, L"Toggle");
            case ROLE_SYSTEM_PUSHBUTTON: return accessibleText(result, L"Press");
            default: return S_FALSE;
        }
    }

    HRESULT STDMETHODCALLTYPE accSelect(long flags, VARIANT child) override {
        if (!valid(child)) return E_INVALIDARG;
        if (!window()) return CO_E_OBJNOTCONNECTED;
        if (flags != SELFLAG_TAKEFOCUS) return E_INVALIDARG;
        return SendMessageW(hwnd_, kAccessibleAction, static_cast<WPARAM>(child.lVal), 0) ? S_OK : S_FALSE;
    }

    HRESULT STDMETHODCALLTYPE accLocation(long* x, long* y, long* width, long* height,
                                          VARIANT child) override {
        if (!x || !y || !width || !height) return E_POINTER;
        if (!valid(child)) return E_INVALIDARG;
        const auto* self = window();
        if (!self) return CO_E_OBJNOTCONNECTED;
        const auto bounds = self->controlScreenRect(static_cast<Control>(child.lVal));
        *x = bounds.left;
        *y = bounds.top;
        *width = bounds.right - bounds.left;
        *height = bounds.bottom - bounds.top;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE accNavigate(long direction, VARIANT child, VARIANT* result) override {
        if (!result) return E_POINTER;
        VariantInit(result);
        if (!valid(child)) return E_INVALIDARG;
        const auto* self = window();
        if (!self) return CO_E_OBJNOTCONNECTED;
        const auto count = static_cast<long>(Control::Count);
        long step = 1;
        long id = child.lVal;
        switch (direction) {
            case NAVDIR_FIRSTCHILD: if (id != CHILDID_SELF) return S_FALSE; break;
            case NAVDIR_LASTCHILD: if (id != CHILDID_SELF) return S_FALSE; id = count; step = -1; break;
            case NAVDIR_NEXT: break;
            case NAVDIR_PREVIOUS: step = -1; break;
            default: return E_NOTIMPL;
        }
        for (id += step; id > 0 && id < count; id += step) {
            if (self->visible(static_cast<Control>(id))) return childId(result, id);
        }
        return S_FALSE;
    }

    HRESULT STDMETHODCALLTYPE accHitTest(long x, long y, VARIANT* result) override {
        if (!result) return E_POINTER;
        VariantInit(result);
        const auto* self = window();
        if (!self) return CO_E_OBJNOTCONNECTED;
        const POINT point{x, y};
        if (!layout::contains(self->controlScreenRect(Control::None), point)) return S_FALSE;
        return childId(result, static_cast<long>(self->controlAtScreen(point)));
    }

    HRESULT STDMETHODCALLTYPE accDoDefaultAction(VARIANT child) override {
        if (!valid(child)) return E_INVALIDARG;
        const auto* self = window();
        if (!self) return CO_E_OBJNOTCONNECTED;
        const auto control = static_cast<Control>(child.lVal);
        if (!self->visible(control) || role(control) == ROLE_SYSTEM_SLIDER) return S_FALSE;
        if (!PostMessageW(hwnd_, kAccessibleAction, static_cast<WPARAM>(child.lVal), 1))
            return HRESULT_FROM_WIN32(GetLastError());
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE put_accName(VARIANT, BSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE put_accValue(VARIANT, BSTR) override { return E_NOTIMPL; }

private:
    PlayerWindow* window() const noexcept {
        const auto value = GetWindowLongPtrW(hwnd_, GWLP_USERDATA);
        return value == owner_ ? reinterpret_cast<PlayerWindow*>(value) : nullptr;
    }
    static HRESULT emptyText(VARIANT child, BSTR* result) {
        if (!result) return E_POINTER;
        *result = nullptr;
        return valid(child) ? S_FALSE : E_INVALIDARG;
    }

    const HWND hwnd_;
    const LONG_PTR owner_;
    std::atomic<ULONG> refs_{1};
};

} // namespace

LRESULT accessibleObject(PlayerWindow& window, WPARAM wParam) {
    auto* player = new (std::nothrow) AccessiblePlayer(window);
    if (!player) return 0;
    const auto result = LresultFromObject(IID_IAccessible, wParam, player);
    player->Release();
    return result;
}

} // namespace xpplayer::ui
