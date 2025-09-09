#ifndef QFFMPLAY_H
#define QFFMPLAY_H

#include <QTimer>
#include <QWidget>
#include <QUrl>
#include <QAudioFormat>
#include <QAudioSink>
#include <QMediaDevices>
#include <QLabel>
#include <QVBoxLayout>

#include <atomic>
#include <cstddef>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavdevice/avdevice.h>
#include <libavutil/frame.h>
#include <libswresample/swresample.h>
#include <libavutil/time.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
}

struct SyncedFrame {
    AVFrame* frame;
    double pts;         // 转换为秒单位的呈现时间戳 
};

class safe_sync_queue {
    std::queue<SyncedFrame> q_data;
    std::mutex mt;
    std::condition_variable cv;
public:
    void push(AVFrame* frame, double pts) ;
 
    SyncedFrame pop() ;

    size_t size();
};

class Qffmplay : public QWidget
{
    Q_OBJECT
public:
    Qffmplay(QWidget *parent = nullptr);
    ~Qffmplay();

    void setSource(QUrl url);

    const QUrl& getSource() noexcept(false);;

    void play();

    void stop();

private:
    void playVideo();

    void playAudio();

    void decode_start();

    void handle_flush_streams();

    bool handle_packet();

    void process_frame();

    QUrl url_;
    AVPacket * packet               = nullptr;
    AVFrame *  frame                = nullptr;
    AVFormatContext * format_ctx    = nullptr;
    std::vector<AVCodecContext  * >codec_ctxs;
    double    audio_clock           =  0     ;
    int video_i                     = -1     ;
    int audio_i                     = -1     ;
    safe_sync_queue video_ssq                ;
    safe_sync_queue audio_ssq                ;
    SwsContext* video_sws           = nullptr;
    SwrContext* audio_swr           = nullptr;
    std::atomic_bool is_stop                 ;
    QIODevice* audioIO              = nullptr;
    std::thread * decode_th         = nullptr;
    std::thread * audio_th          = nullptr;
    std::thread * video_th          = nullptr;
    QLabel* videoLabel              = nullptr;
    std::atomic_int64_t current_audio_clock=0;
};
#endif // QFFMPLAY_H
