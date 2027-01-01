// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once

#include <QImage>
#include <QObject>

class QScreen;
class WindowPinWorker;
class WindowPinPosition;

// The selection is in the original screenshot's pixel coordinates, just
// like Canvas::area(). The source is bound once, never re-picked by position.
class WindowPin final : public QObject
{
    Q_OBJECT
public:
    enum class State
    {
        Live,
        Minimized,
        Closed,
        Unavailable
    };
    Q_ENUM ( State )
    static WindowPin* create (
        QScreen* screen,
        QSize    sourceSize,
        QRect    area,
        QString& error,
        QObject* parent = nullptr
    );
    ~WindowPin () override;
    QRect selection () const
    {
        return region;
    }
    QString title () const
    {
        return name;
    }
    State state () const
    {
        return status;
    }
    void setActive ( bool active );
    bool sourceHidden () const;
    void restoreSource ();

signals:
    void frameReady ( QImage frame );
    void stateChanged ( WindowPin::State state );

private:
    explicit WindowPin ( QObject* parent )
        : QObject ( parent )
    {
    }
    QRect              region;
    QString            name;
    State              status   = State::Live;
    WindowPinWorker*   worker   = nullptr;
    WindowPinPosition* position = nullptr;
    bool               active   = false;
};
