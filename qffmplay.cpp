#include <atomic>
#include <chrono>
#include <cstdlib>
#include <qdebug.h>
#include <thread>
#include "qffmplay.h"
#include "check_creturn.h"


void safe_sync_queue::push(AVFrame* frame, double pts) {
    std::unique_lock ul(mt);
    SyncedFrame synced_frame;
    synced_frame.frame = av_frame_alloc();
    av_frame_ref(synced_frame.frame, frame);
    synced_frame.pts = pts;
    q_data.push(synced_frame); 
}

SyncedFrame safe_sync_queue::pop() {
    std::unique_lock ul(mt);
    auto frame = q_data.front(); 
    q_data.pop(); 
    return 
    frame;
}

size_t safe_sync_queue::size()
{
    std::unique_lock ul(mt);
    return q_data.size();
}



Qffmplay::Qffmplay(QWidget *parent): QWidget(parent),is_stop(true)
{
    CHECK_CALL() = avformat_network_init();
        // 视频显示区域
    videoLabel = new QLabel(this);
    videoLabel->setAlignment(Qt::AlignCenter);
    videoLabel->setStyleSheet("background-color: black;");
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->addWidget(videoLabel, 1);
    this->setLayout(mainLayout);
    this->resize(1920,1080);
}

Qffmplay::~Qffmplay()
{
    if(is_stop.load(std::memory_order_acquire) == false)
    {
        is_stop.store(true,std::memory_order_release);
    }
    if(frame)       av_frame_free (&frame);
    if(packet)      av_packet_free (&packet);
    for(auto & codec_ctx : codec_ctxs)
    {
        if(codec_ctx) avcodec_free_context(&codec_ctx);
    }
    if(format_ctx)  avformat_free_context(format_ctx);
    if(audio_swr)   swr_free(&audio_swr);
    if(video_sws)   sws_freeContext(video_sws);
    if(decode_th)   decode_th->join(); delete decode_th; 
    if(audio_th)    audio_th->join(); delete audio_th; 
    if(video_th)    video_th->join(); delete video_th; 
}

void Qffmplay::setSource(QUrl url) 
{
    if(this->is_stop)
    {
        this->url_ = url;
    }else
    {
        qDebug()<<"Fail to SetSource. Is_stop is true.\n";
        return;
    }
    CHECK_CALL() = avformat_open_input(&format_ctx,url_.toString().toStdString().c_str(),NULL,NULL);
    CHECK_CALL() = avformat_find_stream_info(format_ctx,NULL);

    for(int i = 0 ; i < this->format_ctx->nb_streams; i++)
    {
        auto decoder= avcodec_find_decoder(format_ctx->streams[i]->codecpar->codec_id);
        AVCodecContext  * codec_c   = nullptr;
        if(decoder){codec_c = avcodec_alloc_context3 (decoder);}
        else{throw  std::runtime_error("decoder is null");}
        if(!codec_c) {throw  std::runtime_error("codec_c is null");}
        switch (int(format_ctx->streams[i]->codecpar->codec_type)) {
            case AVMEDIA_TYPE_AUDIO:audio_i = i; break;
            case AVMEDIA_TYPE_VIDEO:video_i = i; break;
        }
        
        CHECK_CALL()                 = avcodec_parameters_to_context(codec_c,format_ctx->streams[i]->codecpar);
        CHECK_CALL()                 = avcodec_open2(codec_c,decoder,NULL);
        codec_ctxs.push_back(codec_c);
    }
    
    // 设置音频格式（需与PCM数据匹配）
    QAudioFormat format;
    format.setSampleRate(44100); 
    format.setChannelCount(2); 
    format.setSampleFormat(QAudioFormat::Int16); 
    
    // 选择默认音频设备
    QAudioDevice device = QMediaDevices::defaultAudioOutput();
    QAudioSink* audioSink = new QAudioSink(device, format,this);
    audioIO = audioSink->start(); // 获取写入设备

    return;
}

const QUrl& Qffmplay::getSource()
{
    return this->url_;
}

void Qffmplay::play()
{
    is_stop.store(false,std::memory_order_release);
    decode_th = new std::thread (&Qffmplay::decode_start,this);
    audio_th  = new std::thread (&Qffmplay::playAudio,this);
    video_th  = new std::thread (&Qffmplay::playVideo,this);
}

void Qffmplay::stop()
{
    is_stop.store(true,std::memory_order_release);
}

void Qffmplay::playVideo() {
    uint8_t* dstData[4] = { nullptr };
    int dstLinesize[4] = { 0 };
    int lastWidth = 0, lastHeight = 0;
    AVPixelFormat lastFormat = AV_PIX_FMT_NONE;
    static int64_t start_time = format_ctx->streams[audio_i]->start_time;
    while (!is_stop) {
        if (video_ssq.size()  == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        auto frame = video_ssq.pop(); 
        if (!frame.frame)  return;
 
        if (frame.frame->width  != lastWidth || frame.frame->height  != lastHeight 
            || frame.frame->format  != lastFormat) {
            sws_freeContext(video_sws);
            video_sws = sws_getContext(
                frame.frame->width,  frame.frame->height,  (AVPixelFormat)frame.frame->format, 
                frame.frame->width,  frame.frame->height,  AV_PIX_FMT_RGB32,
                SWS_BILINEAR, nullptr, nullptr, nullptr);
            av_freep(&dstData[0]);
            av_image_alloc(dstData, dstLinesize, frame.frame->width,  frame.frame->height,  
                          AV_PIX_FMT_RGB32, 1);
            lastWidth = frame.frame->width; 
            lastHeight = frame.frame->height; 
            lastFormat = (AVPixelFormat)frame.frame->format; 
        }
 
        if (sws_scale(video_sws, frame.frame->data,  frame.frame->linesize,  0,
                     frame.frame->height,  dstData, dstLinesize) <= 0) {
            qWarning("sws_scale failed!");
            continue;
        }
 
        QImage image(dstData[0], frame.frame->width,  frame.frame->height,  
                    dstLinesize[0], QImage::Format_RGB32);

        int64_t pts = frame.pts * 1e6 - start_time;
        int64_t delay = pts - current_audio_clock.load(std::memory_order_acquire);
        
        if (delay > 0 && delay < 100000) {
            av_usleep(delay);
        }
        else if (delay < -100000) {
            qDebug() << "video underrun:" << delay;
        } 

        videoLabel->setPixmap(QPixmap::fromImage(image).scaled(
            videoLabel->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    av_freep(&dstData[0]);
    sws_freeContext(video_sws);
}

void Qffmplay::playAudio() {
    static int64_t start_time = format_ctx->streams[audio_i]->start_time;
    while (!is_stop) {
        if(audio_ssq.size() == 0) 
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        auto frame = audio_ssq.pop();
        if (!frame.frame)  return; // 安全校验 
        AVChannelLayout out_layout;
        if (!audio_swr) {
            out_layout = AV_CHANNEL_LAYOUT_STEREO;
            CHECK_CALL() = swr_alloc_set_opts2(
            &audio_swr,
            &out_layout,
            AV_SAMPLE_FMT_S16,
            44100,
            &frame.frame->ch_layout,  
            (AVSampleFormat)frame.frame->format, 
            frame.frame->sample_rate,
            0, nullptr
            );
            CHECK_CALL() = swr_init(audio_swr);
        }
        
        
        int out_samples = swr_get_out_samples(audio_swr, frame.frame->nb_samples); 
        int bytes_per_sample = av_get_bytes_per_sample(AV_SAMPLE_FMT_S16);
        int buffer_size = out_samples * bytes_per_sample * out_layout.nb_channels; 
        
        thread_local static std::vector<uint8_t> pcm_buffer;
        pcm_buffer.resize(buffer_size);
        uint8_t* outData[1] = { pcm_buffer.data() };
        int converted_samples = swr_convert(
            audio_swr, outData, out_samples,
            (const uint8_t**)frame.frame->data,  frame.frame->nb_samples 
        );
        
        if (converted_samples > 0 && audioIO) {
            int64_t pts = frame.pts * 1e6;
            int64_t now = av_gettime_relative() - start_time;
            int64_t delay = pts - now;

            if (delay > 0 && delay < 100000) {
                av_usleep(delay);
            }
            else if (delay < -100000) {
                qDebug() << "Audio underrun:" << delay;
            } 
            current_audio_clock.store(pts,std::memory_order_release);
            audioIO->write((const char*)outData[0],  converted_samples * bytes_per_sample * out_layout.nb_channels);
        }
    }
}

void Qffmplay::decode_start() {
    packet = av_packet_alloc();
    frame = av_frame_alloc();
    if (!packet || !frame) {
        qCritical() << "Failed to allocate packet/frame";
        is_stop.store(false,  std::memory_order_release);
    }

    while (!is_stop.load(std::memory_order_acquire))  {
        int ret = av_read_frame(format_ctx, packet);
        
        if (ret == AVERROR_EOF) {
            handle_flush_streams();  
            break;
        }
        
        if (ret < 0) {
            qWarning() << "Read frame error:" << av_err2str(ret);
            break;
        }


        if (packet->stream_index < 0 || packet->stream_index >= static_cast<int>(codec_ctxs.size()))  {
            av_packet_unref(packet);
            continue;
        }


        if (!handle_packet()) {
            qWarning() << "Packet processing failed";
            av_packet_unref(packet);
            break;
        }
        
        av_packet_unref(packet);  
    }

    av_packet_free(&packet);
    av_frame_free(&frame);
}

 
bool Qffmplay::handle_packet() {
    AVCodecContext* codec_ctx = codec_ctxs[packet->stream_index];
    
    int ret = avcodec_send_packet(codec_ctx, packet);
    if (ret < 0) {
        qWarning() << "Send packet error:" << av_err2str(ret);
        return false;
    }
 
    while (true) {
        ret = avcodec_receive_frame(codec_ctx, frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) {
            qWarning() << "Receive frame error:" << av_err2str(ret);
            return false;
        }
        process_frame();
        av_frame_unref(frame);
    }
    return true;
}
 
void Qffmplay::handle_flush_streams() {
    //packet->stream_index 仅代表当前处理的包所属的流，而其他流的解码器可能仍有缓存帧未输出。
    for (auto& codec_ctx : codec_ctxs) {
        avcodec_send_packet(codec_ctx,  nullptr);
        while (true) {
            int ret = avcodec_receive_frame(codec_ctx,  frame);
            if (ret == AVERROR_EOF || ret == AVERROR(EAGAIN)) break;
            if (ret >= 0) {
                process_frame();
                av_frame_unref(frame);
            }
        }
    }
}
void Qffmplay::process_frame()
{
    if (!frame) return;
    if(frame->width > 0)
    {
        double pts = (frame->pts - format_ctx->streams[video_i]->start_time)* av_q2d(format_ctx->streams[video_i]->time_base); // 转换为秒
        video_ssq.push(frame,  pts);
    }

    if(frame->sample_rate > 0 )
    {
        double pts =  (frame->pts - format_ctx->streams[audio_i]->start_time)* av_q2d(format_ctx->streams[audio_i]->time_base); // 转换为秒
        audio_ssq.push(frame,  pts);
    }
}