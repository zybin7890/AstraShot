#include "screencast.h"

#ifdef Q_OS_LINUX
#pragma push_macro( "signals" )
#undef signals
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#pragma pop_macro( "signals" )

namespace
{
class VideoReader final : public PipeReader
{
public:
    GstElement* pipeline = nullptr;
    GstAppSink* sink     = nullptr;
    GstBus*     events   = nullptr;
    ~VideoReader () override
    {
        if ( pipeline )
            gst_element_set_state ( pipeline, GST_STATE_NULL );
        if ( events )
            gst_object_unref ( events );
        if ( sink )
            gst_object_unref ( sink );
        if ( pipeline )
            gst_object_unref ( pipeline );
    }
    QImage pull ( QString& error ) override
    {
        if ( auto msg = gst_bus_pop_filtered ( events, GstMessageType ( GST_MESSAGE_ERROR | GST_MESSAGE_EOS ) ) )
        {
            error = "共享画面已中断。";
            if ( GST_MESSAGE_TYPE ( msg ) == GST_MESSAGE_ERROR )
            {
                GError* reason = nullptr;
                gst_message_parse_error ( msg, &reason, nullptr );
                if ( reason )
                    error += QString::fromUtf8 ( reason->message );
                g_clear_error ( &reason );
            }
            gst_message_unref ( msg );
            return {};
        }
        auto sample = gst_app_sink_try_pull_sample ( sink, 0 );
        if ( !sample )
            return {};
        QImage        result;
        GstVideoInfo  info;
        GstVideoFrame mapped{};
        gst_video_info_init ( &info );
        auto caps   = gst_sample_get_caps ( sample );
        auto buffer = gst_sample_get_buffer ( sample );
        if ( caps && buffer && gst_video_info_from_caps ( &info, caps )
             && gst_video_frame_map ( &mapped, &info, buffer, GST_MAP_READ ) )
        {
            auto data   = static_cast<const uchar*> ( GST_VIDEO_FRAME_PLANE_DATA ( &mapped, 0 ) );
            int  stride = GST_VIDEO_FRAME_PLANE_STRIDE ( &mapped, 0 );
            int  w = GST_VIDEO_FRAME_WIDTH ( &mapped ), h = GST_VIDEO_FRAME_HEIGHT ( &mapped );
            if ( data && stride >= w * 4 && w > 0 && h > 0 )
                result = QImage ( data, w, h, stride, QImage::Format_RGB32 ).copy ();
            gst_video_frame_unmap ( &mapped );
        }
        gst_sample_unref ( sample );
        if ( result.isNull () )
            error = "无法映射共享画面，请检查 PipeWire 视频格式。";
        return result;
    }
};
} // namespace
#endif

std::unique_ptr<PipeReader> PipeReader::open ( int fd, uint node, quint64 serial, QString& error )
{
#ifdef Q_OS_LINUX
    if ( !gst_init_check ( nullptr, nullptr, nullptr ) )
    {
        error = "GStreamer 初始化失败。";
        return {};
    }
    auto    reader   = std::make_unique<VideoReader> ();
    GError* problem  = nullptr;
    reader->pipeline = gst_parse_launch (
        "pipewiresrc name=src always-copy=true ! queue max-size-buffers=2 leaky=downstream "
        "! videoconvert ! video/x-raw,format=BGRx "
        "! appsink name=frames max-buffers=1 drop=true sync=false enable-last-sample=false",
        &problem
    );
    if ( problem || !reader->pipeline )
    {
        error = "请检查 gstreamer1.0-pipewire 和 gstreamer1.0-plugins-base。";
        if ( problem )
            error += QString::fromUtf8 ( problem->message );
        g_clear_error ( &problem );
        return {};
    }
    auto source    = gst_bin_get_by_name ( GST_BIN ( reader->pipeline ), "src" );
    reader->sink   = GST_APP_SINK ( gst_bin_get_by_name ( GST_BIN ( reader->pipeline ), "frames" ) );
    reader->events = gst_element_get_bus ( reader->pipeline );
    if ( !source || !reader->sink || !reader->events )
    {
        if ( source )
            gst_object_unref ( source );
        error = "缺少 GStreamer 视频组件。";
        return {};
    }
    // Keep the portal fd alive for the lifetime of this pipeline. Never
    // connect to the default PipeWire daemon as a substitute for this fd.
    g_object_set ( source, "fd", fd, nullptr );
    if ( serial )
        g_object_set ( source, "target-object", QByteArray::number ( serial ).constData (), nullptr );
    else
        g_object_set ( source, "path", QByteArray::number ( node ).constData (), nullptr );
    gst_object_unref ( source );
    if ( gst_element_set_state ( reader->pipeline, GST_STATE_PLAYING ) == GST_STATE_CHANGE_FAILURE )
    {
        error = "无法启动 PipeWire 视频流。";
        return {};
    }
    return reader;
#else
    Q_UNUSED ( fd )
    Q_UNUSED ( node )
    Q_UNUSED ( serial )
    error = "PipeWire 录屏仅在 Linux 上可用。";
    return {};
#endif
}
