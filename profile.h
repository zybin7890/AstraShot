#pragma once
#include <QImage>
#include <QJsonObject>
#include <QString>

namespace PixProfile
{
// Persist only validated display and interaction preferences, never scripts.
QString            filePath ();
QString            translationKey ();
bool               importFile ( const QString& file, QString& error );
void               load ();
const QJsonObject& values ();
bool               autoSave ( const QImage& image, QString& error );
bool               copyAfterSave ();
} // namespace PixProfile
