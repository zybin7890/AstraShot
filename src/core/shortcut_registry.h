// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QKeySequence>
#include <QList>
#include <QString>
#include <QStringList>

class QKeyEvent;

enum class ShortcutCategory
{
    Common,
    Capture,
    LongShot,
    PinWindow,
    ImagePin,
    DynamicPin,
    TextPin,
    WindowPin
};

struct GlobalActionDef
{
    QString id;
    QString title;
    QString defaultKey;
    QString pixpinKey;
    bool    defaultTray = true;
    QString iconName;
};

struct LocalShortcutDef
{
    ShortcutCategory category;
    QString          id;
    QString          title;
    QString          defaultKey;
    QString          pixpinKey;
};

class ShortcutRegistry
{
public:
    static const QList<GlobalActionDef>&  globalActions ();
    static const QList<LocalShortcutDef>& localShortcuts ();
    static QString                        categoryTitle ( ShortcutCategory category );
    static QList<LocalShortcutDef>        localShortcutsIn ( ShortcutCategory category );

    // Runtime lookup & mutation backed by QSettings + PixProfile
    static QString globalKey ( const QString& id );
    static void    setGlobalKey ( const QString& id, const QString& portableSequence );
    static bool    globalShowOnTray ( const QString& id );
    static void    setGlobalShowOnTray ( const QString& id, bool show );

    static QString localKey ( const QString& id );
    static void    setLocalKey ( const QString& id, const QString& portableSequence );
    static bool    matchesLocal ( const QString& id, int key, Qt::KeyboardModifiers mods );
    static bool    matchesLocal ( const QString& id, const QKeyEvent* event );

    static void resetAllGlobal ();
    static void resetAllLocal ();
    static void clearAllGlobal ();
};
