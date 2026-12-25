#pragma once

#include "../../include/uapi/proto/keymap.h"

#include <QString>
#include <Qt>
#include <cctype>

struct PxKeyEventDecoded {
    int key = 0;
    Qt::KeyboardModifiers mods = Qt::NoModifier;
    QString text;
    bool release = false;
    bool emitEvent = false;
};

class PxKeymapDecoder {
public:
    void resetModifiers() {
        m_shift = false;
        m_ctrl = false;
        m_alt = false;
        m_e0 = false;
    }

    PxKeyEventDecoded decode(int sc) {
        PxKeyEventDecoded out;

        if (sc == static_cast<int>(PX_SC_EXTENDED_PREFIX)) {
            m_e0 = true;
            return out;
        }
        bool wasE0 = m_e0;
        m_e0 = false;

        if (sc == static_cast<int>(PX_SC_LSHIFT) || sc == static_cast<int>(PX_SC_RSHIFT)) { m_shift = true; return out; }
        if (sc == static_cast<int>(PX_SC_LSHIFT_BREAK) || sc == static_cast<int>(PX_SC_RSHIFT_BREAK)) { m_shift = false; return out; }
        if (sc == static_cast<int>(PX_SC_LCTRL)) { m_ctrl = true; return out; }
        if (sc == static_cast<int>(PX_SC_LCTRL_BREAK)) { m_ctrl = false; return out; }
        if (sc == static_cast<int>(PX_SC_LALT)) { m_alt = true; return out; }
        if (sc == static_cast<int>(PX_SC_LALT_BREAK)) { m_alt = false; return out; }
        if (sc == static_cast<int>(PX_SC_CAPSLOCK)) { m_caps = !m_caps; return out; }

        out.release = (sc & static_cast<int>(PX_SC_RELEASE_BIT)) != 0;
        int code = sc & static_cast<int>(PX_SC_CODE_MASK);

        if (m_shift) out.mods |= Qt::ShiftModifier;
        if (m_ctrl)  out.mods |= Qt::ControlModifier;
        if (m_alt)   out.mods |= Qt::AltModifier;

        static const char norm[128] = {
            0, 0, '1','2','3','4','5','6','7','8','9','0','-','=', 0, '\t',
            'q','w','e','r','t','y','u','i','o','p','[',']', 0, 0,
            'a','s','d','f','g','h','j','k','l',';','\'','`', 0, '\\',
            'z','x','c','v','b','n','m',',','.','/', 0, '*', 0, ' '
        };
        static const char shft[128] = {
            0, 0, '!','@','#','$','%','^','&','*','(',')','_','+', 0, '\t',
            'Q','W','E','R','T','Y','U','I','O','P','{','}', 0, 0,
            'A','S','D','F','G','H','J','K','L',':','"','~', 0, '|',
            'Z','X','C','V','B','N','M','<','>','?', 0, '*', 0, ' '
        };

        if (wasE0) {
            switch (static_cast<uint32_t>(code)) {
            case PX_SC_E0_LEFT:     out.key = Qt::Key_Left; break;
            case PX_SC_E0_RIGHT:    out.key = Qt::Key_Right; break;
            case PX_SC_E0_UP:       out.key = Qt::Key_Up; break;
            case PX_SC_E0_DOWN:     out.key = Qt::Key_Down; break;
            case PX_SC_E0_HOME:     out.key = Qt::Key_Home; break;
            case PX_SC_E0_END:      out.key = Qt::Key_End; break;
            case PX_SC_E0_PAGEUP:   out.key = Qt::Key_PageUp; break;
            case PX_SC_E0_PAGEDOWN: out.key = Qt::Key_PageDown; break;
            case PX_SC_E0_INSERT:   out.key = Qt::Key_Insert; break;
            case PX_SC_E0_DELETE:   out.key = Qt::Key_Delete; break;
            case PX_SC_E0_ENTER:    out.key = Qt::Key_Enter; out.text = QStringLiteral("\r"); break;
            default: break;
            }
        } else if (code == static_cast<int>(PX_SC_BACKSPACE)) {
            out.key = Qt::Key_Backspace;
            out.text = QStringLiteral("\b");
        } else if (code == static_cast<int>(PX_SC_ENTER)) {
            out.key = Qt::Key_Return;
            out.text = QStringLiteral("\r");
        } else if (code == static_cast<int>(PX_SC_ESC)) {
            out.key = Qt::Key_Escape;
        } else if (code == static_cast<int>(PX_SC_TAB)) {
            out.key = Qt::Key_Tab;
            out.text = QStringLiteral("\t");
        } else if (code >= static_cast<int>(PX_SC_F1) && code <= static_cast<int>(PX_SC_F10)) {
            out.key = Qt::Key_F1 + (code - static_cast<int>(PX_SC_F1));
        } else if (code == static_cast<int>(PX_SC_F11)) {
            out.key = Qt::Key_F11;
        } else if (code == static_cast<int>(PX_SC_F12)) {
            out.key = Qt::Key_F12;
        } else if (code < 128 && norm[code]) {
            bool upper = m_shift;
            if (m_caps && norm[code] >= 'a' && norm[code] <= 'z') {
                upper = !upper;
            }
            char ch = upper ? shft[code] : norm[code];
            out.key = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(norm[code])));
            if (m_ctrl && norm[code] >= 'a' && norm[code] <= 'z') {
                out.text = QChar(norm[code] - 'a' + 1);
            } else {
                out.text = QChar(ch);
            }
        }

        if (out.release) {
            out.text.clear();
        }
        out.emitEvent = (out.key != 0);
        return out;
    }

    bool shiftDown() const { return m_shift; }
    bool ctrlDown() const { return m_ctrl; }
    bool altDown() const { return m_alt; }

private:
    bool m_shift = false;
    bool m_ctrl = false;
    bool m_alt = false;
    bool m_caps = false;
    bool m_e0 = false;
};
