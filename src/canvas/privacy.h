// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once

#include <atomic>
#include <memory>
#include <QImage>
#include <QList>
#include <QObject>
#include <QRect>
#include <QString>

enum class PrivacyKind
{
    Text,
    Phone,
    Email,
    Url,
    Ip,
    Nickname,
    Avatar,
    Qr
};

struct PrivacyTarget
{
    QRect       rect; // Local image pixels, never device-independent screen coordinates.
    int         group  = 0;
    PrivacyKind kind   = PrivacyKind::Text;
    bool        active = false;
};
Q_DECLARE_METATYPE ( PrivacyTarget )

class PrivacyScan final : public QObject
{
    Q_OBJECT
public:
    explicit PrivacyScan ( QObject* parent = nullptr );
    ~PrivacyScan () override;
    static Qt::GlobalColor textBackground ( const QImage& image );
    void                   start ( QImage image );
    void                   cancel ();
    bool                   running () const;

signals:
    void finished ( QList<PrivacyTarget> targets, QString warning );

private:
    std::shared_ptr<std::atomic_bool> pending;
};
