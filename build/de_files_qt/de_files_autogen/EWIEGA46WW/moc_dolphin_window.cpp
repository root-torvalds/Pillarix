/****************************************************************************
** Meta object code from reading C++ file 'dolphin_window.h'
**
** Created by: The Qt Meta Object Compiler version 68 (Qt 6.8.2)
**
** WARNING! All changes made in this file will be lost!
*****************************************************************************/

#include "../../../../user/de_files_qt/dolphin_window.h"
#include <QtGui/qtextcursor.h>
#include <QtCore/qmetatype.h>

#include <QtCore/qtmochelpers.h>

#include <memory>


#include <QtCore/qxptype_traits.h>
#if !defined(Q_MOC_OUTPUT_REVISION)
#error "The header file 'dolphin_window.h' doesn't include <QObject>."
#elif Q_MOC_OUTPUT_REVISION != 68
#error "This file was generated using the moc from 6.8.2. It"
#error "cannot be used with the include files from this version of Qt."
#error "(The moc has changed too much.)"
#endif

#ifndef Q_CONSTINIT
#define Q_CONSTINIT
#endif

QT_WARNING_PUSH
QT_WARNING_DISABLE_DEPRECATED
QT_WARNING_DISABLE_GCC("-Wuseless-cast")
namespace {
struct qt_meta_tag_ZN13DolphinWindowE_t {};
} // unnamed namespace


#ifdef QT_MOC_HAS_STRINGDATA
static constexpr auto qt_meta_stringdata_ZN13DolphinWindowE = QtMocHelpers::stringData(
    "DolphinWindow",
    "onPlaceClicked",
    "",
    "QListWidgetItem*",
    "item",
    "onTabChanged",
    "index",
    "onTabClose",
    "onNewTab",
    "path",
    "onToggleSplit",
    "onToggleViewMode",
    "onToggleHidden",
    "checked",
    "onToggleInfo",
    "onFilterChanged",
    "text",
    "onNewFolder",
    "onNewFile",
    "onRefreshAll",
    "onOpenTerminal",
    "onPaneAction",
    "action",
    "targetPath",
    "onUpdateInfoAndStatus",
    "onThemeTick"
);
#else  // !QT_MOC_HAS_STRINGDATA
#error "qtmochelpers.h not found or too old."
#endif // !QT_MOC_HAS_STRINGDATA

Q_CONSTINIT static const uint qt_meta_data_ZN13DolphinWindowE[] = {

 // content:
      12,       // revision
       0,       // classname
       0,    0, // classinfo
      17,   14, // methods
       0,    0, // properties
       0,    0, // enums/sets
       0,    0, // constructors
       0,       // flags
       0,       // signalCount

 // slots: name, argc, parameters, tag, flags, initial metatype offsets
       1,    1,  116,    2, 0x08,    1 /* Private */,
       5,    1,  119,    2, 0x08,    3 /* Private */,
       7,    1,  122,    2, 0x08,    5 /* Private */,
       8,    1,  125,    2, 0x08,    7 /* Private */,
       8,    0,  128,    2, 0x28,    9 /* Private | MethodCloned */,
      10,    0,  129,    2, 0x08,   10 /* Private */,
      11,    0,  130,    2, 0x08,   11 /* Private */,
      12,    1,  131,    2, 0x08,   12 /* Private */,
      14,    1,  134,    2, 0x08,   14 /* Private */,
      15,    1,  137,    2, 0x08,   16 /* Private */,
      17,    0,  140,    2, 0x08,   18 /* Private */,
      18,    0,  141,    2, 0x08,   19 /* Private */,
      19,    0,  142,    2, 0x08,   20 /* Private */,
      20,    0,  143,    2, 0x08,   21 /* Private */,
      21,    2,  144,    2, 0x08,   22 /* Private */,
      24,    0,  149,    2, 0x08,   25 /* Private */,
      25,    0,  150,    2, 0x08,   26 /* Private */,

 // slots: parameters
    QMetaType::Void, 0x80000000 | 3,    4,
    QMetaType::Void, QMetaType::Int,    6,
    QMetaType::Void, QMetaType::Int,    6,
    QMetaType::Void, QMetaType::QString,    9,
    QMetaType::Void,
    QMetaType::Void,
    QMetaType::Void,
    QMetaType::Void, QMetaType::Bool,   13,
    QMetaType::Void, QMetaType::Bool,   13,
    QMetaType::Void, QMetaType::QString,   16,
    QMetaType::Void,
    QMetaType::Void,
    QMetaType::Void,
    QMetaType::Void,
    QMetaType::Void, QMetaType::QString, QMetaType::QString,   22,   23,
    QMetaType::Void,
    QMetaType::Void,

       0        // eod
};

Q_CONSTINIT const QMetaObject DolphinWindow::staticMetaObject = { {
    QMetaObject::SuperData::link<QMainWindow::staticMetaObject>(),
    qt_meta_stringdata_ZN13DolphinWindowE.offsetsAndSizes,
    qt_meta_data_ZN13DolphinWindowE,
    qt_static_metacall,
    nullptr,
    qt_incomplete_metaTypeArray<qt_meta_tag_ZN13DolphinWindowE_t,
        // Q_OBJECT / Q_GADGET
        QtPrivate::TypeAndForceComplete<DolphinWindow, std::true_type>,
        // method 'onPlaceClicked'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        QtPrivate::TypeAndForceComplete<QListWidgetItem *, std::false_type>,
        // method 'onTabChanged'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        QtPrivate::TypeAndForceComplete<int, std::false_type>,
        // method 'onTabClose'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        QtPrivate::TypeAndForceComplete<int, std::false_type>,
        // method 'onNewTab'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        QtPrivate::TypeAndForceComplete<const QString &, std::false_type>,
        // method 'onNewTab'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        // method 'onToggleSplit'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        // method 'onToggleViewMode'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        // method 'onToggleHidden'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        QtPrivate::TypeAndForceComplete<bool, std::false_type>,
        // method 'onToggleInfo'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        QtPrivate::TypeAndForceComplete<bool, std::false_type>,
        // method 'onFilterChanged'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        QtPrivate::TypeAndForceComplete<const QString &, std::false_type>,
        // method 'onNewFolder'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        // method 'onNewFile'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        // method 'onRefreshAll'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        // method 'onOpenTerminal'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        // method 'onPaneAction'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        QtPrivate::TypeAndForceComplete<const QString &, std::false_type>,
        QtPrivate::TypeAndForceComplete<const QString &, std::false_type>,
        // method 'onUpdateInfoAndStatus'
        QtPrivate::TypeAndForceComplete<void, std::false_type>,
        // method 'onThemeTick'
        QtPrivate::TypeAndForceComplete<void, std::false_type>
    >,
    nullptr
} };

void DolphinWindow::qt_static_metacall(QObject *_o, QMetaObject::Call _c, int _id, void **_a)
{
    auto *_t = static_cast<DolphinWindow *>(_o);
    if (_c == QMetaObject::InvokeMetaMethod) {
        switch (_id) {
        case 0: _t->onPlaceClicked((*reinterpret_cast< std::add_pointer_t<QListWidgetItem*>>(_a[1]))); break;
        case 1: _t->onTabChanged((*reinterpret_cast< std::add_pointer_t<int>>(_a[1]))); break;
        case 2: _t->onTabClose((*reinterpret_cast< std::add_pointer_t<int>>(_a[1]))); break;
        case 3: _t->onNewTab((*reinterpret_cast< std::add_pointer_t<QString>>(_a[1]))); break;
        case 4: _t->onNewTab(); break;
        case 5: _t->onToggleSplit(); break;
        case 6: _t->onToggleViewMode(); break;
        case 7: _t->onToggleHidden((*reinterpret_cast< std::add_pointer_t<bool>>(_a[1]))); break;
        case 8: _t->onToggleInfo((*reinterpret_cast< std::add_pointer_t<bool>>(_a[1]))); break;
        case 9: _t->onFilterChanged((*reinterpret_cast< std::add_pointer_t<QString>>(_a[1]))); break;
        case 10: _t->onNewFolder(); break;
        case 11: _t->onNewFile(); break;
        case 12: _t->onRefreshAll(); break;
        case 13: _t->onOpenTerminal(); break;
        case 14: _t->onPaneAction((*reinterpret_cast< std::add_pointer_t<QString>>(_a[1])),(*reinterpret_cast< std::add_pointer_t<QString>>(_a[2]))); break;
        case 15: _t->onUpdateInfoAndStatus(); break;
        case 16: _t->onThemeTick(); break;
        default: ;
        }
    }
}

const QMetaObject *DolphinWindow::metaObject() const
{
    return QObject::d_ptr->metaObject ? QObject::d_ptr->dynamicMetaObject() : &staticMetaObject;
}

void *DolphinWindow::qt_metacast(const char *_clname)
{
    if (!_clname) return nullptr;
    if (!strcmp(_clname, qt_meta_stringdata_ZN13DolphinWindowE.stringdata0))
        return static_cast<void*>(this);
    return QMainWindow::qt_metacast(_clname);
}

int DolphinWindow::qt_metacall(QMetaObject::Call _c, int _id, void **_a)
{
    _id = QMainWindow::qt_metacall(_c, _id, _a);
    if (_id < 0)
        return _id;
    if (_c == QMetaObject::InvokeMetaMethod) {
        if (_id < 17)
            qt_static_metacall(this, _c, _id, _a);
        _id -= 17;
    }
    if (_c == QMetaObject::RegisterMethodArgumentMetaType) {
        if (_id < 17)
            *reinterpret_cast<QMetaType *>(_a[0]) = QMetaType();
        _id -= 17;
    }
    return _id;
}
QT_WARNING_POP
