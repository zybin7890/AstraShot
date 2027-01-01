// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <functional>
#include <QObject>
#include <QString>
#include <QStringList>

struct LocalTranslationModel
{
    QString id;
    QString from;
    QString to;
    QString kind;
    QString folder;
    QString displayTitle () const;
};

class TranslationDaemon final : public QObject
{
    Q_OBJECT
public:
    static TranslationDaemon& instance ();

    bool                         isAvailable () const;
    QString                      enginePath () const;
    QList<LocalTranslationModel> availableModels () const;
    int                          chooseBestModel ( const QString& sampleText, bool allowFallback ) const;
    int                          reverseModelIndex ( int modelIndex ) const;

    // Async translation reusing a warm resident worker process per model.
    using Callback = std::function<void ( const QString& translated, const QString& error )>;
    void translate ( const QString& text, int modelIndex, Callback cb );
    void shutdown ();

private:
    explicit TranslationDaemon ( QObject* parent = nullptr );
    ~TranslationDaemon () override;

    void discover ();

    QString                      engine;
    QStringList                  prefixArgs;
    QList<LocalTranslationModel> models;
    bool                         discovered = false;
};
