#pragma once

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

        if (sc == 0xE0) {
            m_e0 = true;
            return out;
        }
        bool wasE0 = m_e0;
        m_e0 = false;

        if (sc == 0x2A || sc == 0x36) { m_shift = true; return out; }
        if (sc == 0xAA || sc == 0xB6) { m_shift = false; return out; }
        if (sc == 0x1D) { m_ctrl = true; return out; }
        if (sc == 0x9D) { m_ctrl = false; return out; }
        if (sc == 0x38) { m_alt = true; return out; }
        if (sc == 0xB8) { m_alt = false; return out; }
        if (sc == 0x3A) { m_caps = !m_caps; return out; }

        out.release = (sc & 0x80) != 0;
        int code = sc & 0x7F;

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
            switch (code) {
            case 0x4B: out.key = Qt::Key_Left; break;
            case 0x4D: out.key = Qt::Key_Right; break;
            case 0x48: out.key = Qt::Key_Up; break;
            case 0x50: out.key = Qt::Key_Down; break;
            case 0x47: out.key = Qt::Key_Home; break;
            case 0x4F: out.key = Qt::Key_End; break;
            case 0x49: out.key = Qt::Key_PageUp; break;
            case 0x51: out.key = Qt::Key_PageDown; break;
            case 0x52: out.key = Qt::Key_Insert; break;
            case 0x53: out.key = Qt::Key_Delete; break;
            case 0x1C: out.key = Qt::Key_Enter; out.text = QStringLiteral("\r"); break;
            default: break;
            }
        } else if (code == 0x0E) {
            out.key = Qt::Key_Backspace;
            out.text = QStringLiteral("\b");
        } else if (code == 0x1C) {
            out.key = Qt::Key_Return;
            out.text = QStringLiteral("\r");
        } else if (code == 0x01) {
            out.key = Qt::Key_Escape;
        } else if (code == 0x0F) {
            out.key = Qt::Key_Tab;
            out.text = QStringLiteral("\t");
        } else if (code >= 0x3B && code <= 0x44) {
            out.key = Qt::Key_F1 + (code - 0x3B);
        } else if (code == 0x57) {
            out.key = Qt::Key_F11;
        } else if (code == 0x58) {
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
