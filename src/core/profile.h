// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QImage>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QString>

class ProfileNotifier final : public QObject
{
    Q_OBJECT
public:
    explicit ProfileNotifier ( QObject* parent = nullptr )
        : QObject ( parent )
    {
    }
signals:
    void changed ( const QString& key );
    void reloaded ();
};

namespace PixProfile
{
// Bidirectional validated preference engine compatible with PixPinConfig.json / AstraShot.pixpin.json.
QString            filePath ();
QString            translationKey ();
bool               clearedShortcut ( const QString& action );
bool               importFile ( const QString& file, QString& error );
bool               exportFile ( const QString& file, QString& error );
void               load ();
bool               save ( QString* error = nullptr );
const QJsonObject& values ();
QJsonValue         value ( const QString& key, const QJsonValue& fallback = {} );
void               setValue ( const QString& key, const QJsonValue& value, bool persist = true );
void               resetToDefaults ();
ProfileNotifier*   notifier ();
bool               autoSave ( const QImage& image, QString& error );
bool               copyAfterSave ();
void               copyImage ( const QImage& image, QString path = {} );
} // namespace PixProfile
