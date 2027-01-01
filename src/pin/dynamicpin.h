// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once

#include <memory>
#include <QElapsedTimer>
#include <QImage>
#include <QTimer>

class DynamicPin final : public QObject
{
    Q_OBJECT
public:
    // A null return leaves still images to the regular image loader.
    static DynamicPin* fromFile ( const QString& path, QObject* parent = nullptr );
    static DynamicPin* fromData ( const QByteArray& data, QObject* parent = nullptr );
    ~DynamicPin () override;

    const QImage& frame () const
    {
        return image;
    }
    int index () const
    {
        return current;
    }
    int    count () const;
    double speed () const
    {
        return rate;
    }
    bool playing () const
    {
        return active;
    }
    const QByteArray& bytes () const;
    QString           suffix () const;

    void toggle ();
    void step ( int direction );
    void changeSpeed ( int direction ); // zero resets to 1x
    void suspend ( bool hidden );       // temporary, preserves the user's pause state
    void restore ( int index, double speed, bool playing );

signals:
    void frameChanged ();
    void playbackChanged ();

private:
    struct Source;
    explicit DynamicPin ( std::unique_ptr<Source> data, QObject* parent );
    void schedule ();
    void interrupt ();
    bool seek ( int index );

    std::unique_ptr<Source> source;
    QImage                  image;
    QTimer                  timer;
    QElapsedTimer           clock;
    int                     current = -1;
    double                  rate = 1, remaining = 0;
    bool                    active = true, suspended = false;
};
