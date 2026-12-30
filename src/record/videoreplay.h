#pragma once
#include <memory>
#include <QJsonObject>
#include <QWidget>

// The microphone/system labels describe existing tracks. Playback never opens an input device.
class VideoReplay final : public QWidget
{
    Q_OBJECT
public:
    enum class Tracks
    {
        Silent,
        System,
        Microphone,
        LocalFile
    };
    explicit VideoReplay ( QWidget* parent = nullptr );
    ~VideoReplay () override;
    void        open ( const QString& file, Tracks source, const QJsonObject& preferences, QSize content = {} );
    bool        ready () const;
    bool        needsExport () const;
    QString     suffix () const;
    bool        exportTo ( const QString& destination, QString& error );
    void        pause ();
    static void openLocal ( QWidget* parent, const QJsonObject& preferences );
signals:
    void availabilityChanged ( bool ready );

private:
    struct State;
    std::unique_ptr<State> d;
};
