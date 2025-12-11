#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <unistd.h>


#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libavutil/audio_fifo.h> 
#include <libavutil/error.h>      

#define AUDIO_DIR  "./doc"
#define VIDEO_PATH "./thumbnail/Cat_loop.mp4"
#define RTMP_URL "rtmp://a.rtmp.youtube.com/live2/XXXX-XXXX-XXXX-XXXX-XXXX" // replace with your own stream key



char *audio_files[100];
int audio_file_count = 0;
static int64_t v_frame_count = 0;

void load_audio_files() {
    DIR *dir = opendir(AUDIO_DIR);
    if (!dir) {
        perror("Failed to open audio dir");
        exit(1);
    }
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (strstr(entry->d_name, ".mp3")) {
            size_t path_len = strlen(AUDIO_DIR) + 1 + strlen(entry->d_name) + 1;
            char *fullpath = (char *)malloc(path_len);
            if (!fullpath) {
                perror("malloc failed");
                exit(1);
            }
            snprintf(fullpath, path_len, "%s/%s", AUDIO_DIR, entry->d_name);
            audio_files[audio_file_count++] = fullpath;
        }
    }
    closedir(dir);
    if (audio_file_count == 0) {
        fprintf(stderr, "No .mp3 files found in %s\n", AUDIO_DIR);
        exit(1);
    }
}

void free_audio_files() {
    for (int i = 0; i < audio_file_count; i++) {
        free(audio_files[i]);
    }
}

char *get_random_audio() {
    return audio_files[rand() % audio_file_count];
}

int encode_and_mux_audio(AVCodecContext *enc_ctx, AVFormatContext *out_ctx, 
                         AVStream *out_audio_stream, AVAudioFifo *fifo, int64_t *a_pts_offset) {
    AVFrame *frame_out = av_frame_alloc();
    AVPacket *enc_pkt = av_packet_alloc();
    if (!frame_out || !enc_pkt) {
        if (frame_out) av_frame_free(&frame_out);
        if (enc_pkt) av_packet_free(&enc_pkt);
        return -1;
    }
    while (av_audio_fifo_size(fifo) >= enc_ctx->frame_size) {
        frame_out->nb_samples = enc_ctx->frame_size;
        frame_out->channel_layout = enc_ctx->channel_layout;
        frame_out->format = enc_ctx->sample_fmt;
        frame_out->sample_rate = enc_ctx->sample_rate;
        if (av_frame_get_buffer(frame_out, 0) < 0) {
            fprintf(stderr, "Could not allocate frame output buffer.\n");
            av_frame_free(&frame_out);
            av_packet_free(&enc_pkt);
            return -1;
        }
        if (av_audio_fifo_read(fifo, (void **)frame_out->data, enc_ctx->frame_size) < enc_ctx->frame_size) {
            fprintf(stderr, "Could not read data from FIFO.\n");
            av_frame_free(&frame_out);
            av_packet_free(&enc_pkt);
            return -1;
        }
        frame_out->pts = av_rescale_q(*a_pts_offset, out_audio_stream->time_base, enc_ctx->time_base);
        if (avcodec_send_frame(enc_ctx, frame_out) < 0) {
             fprintf(stderr, "Error encoding frame.\n");
             av_frame_free(&frame_out);
             av_packet_free(&enc_pkt);
             return -1;
        }
        while (avcodec_receive_packet(enc_ctx, enc_pkt) == 0) {
            enc_pkt->pts = av_rescale_q(enc_pkt->pts, enc_ctx->time_base, out_audio_stream->time_base) + *a_pts_offset;
            enc_pkt->dts = enc_pkt->pts;
            enc_pkt->stream_index = out_audio_stream->index;
            if (av_interleaved_write_frame(out_ctx, enc_pkt) < 0) {
                fprintf(stderr, "Error writing audio packet.\n");
                av_frame_free(&frame_out);
                av_packet_free(&enc_pkt);
                return -1;
            }
            av_packet_unref(enc_pkt);
        }
        int64_t frame_duration_in_tb = av_rescale_q(enc_ctx->frame_size, enc_ctx->time_base, out_audio_stream->time_base);
        *a_pts_offset += frame_duration_in_tb;
        av_frame_unref(frame_out);
    }
    av_frame_free(&frame_out);
    av_packet_free(&enc_pkt);
    return 0;
}



int main() {

    srand(time(NULL));
    avformat_network_init();
    load_audio_files();

    AVFormatContext *video_ctx = NULL;
    if (avformat_open_input(&video_ctx, VIDEO_PATH, NULL, NULL) != 0) return -1;
    if (avformat_find_stream_info(video_ctx, NULL) < 0) return -1;
    int video_stream_index = av_find_best_stream(video_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (video_stream_index < 0) return -1;
    AVStream *in_video_stream = video_ctx->streams[video_stream_index];

    // 2. Output Context (FLV/RTMP)
    AVFormatContext *out_ctx = NULL;
    avformat_alloc_output_context2(&out_ctx, NULL, "flv", RTMP_URL);
    if (!out_ctx) return -1;
    
    // 3. Output Video Stream
    AVStream *out_video_stream = avformat_new_stream(out_ctx, NULL);
    if (!out_video_stream) return -1;
    avcodec_parameters_copy(out_video_stream->codecpar, in_video_stream->codecpar);
    out_video_stream->codecpar->codec_tag = 0;

    // 4. Output Audio Stream (AAC)
    AVCodec *aac = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!aac) return -1;
    AVStream *out_audio_stream = avformat_new_stream(out_ctx, NULL);
    if (!out_audio_stream) return -1;
    AVCodecContext *enc_ctx = avcodec_alloc_context3(aac);
    if (!enc_ctx) return -1;
    
    enc_ctx->channels = 2;
    enc_ctx->channel_layout = AV_CH_LAYOUT_STEREO;
    enc_ctx->sample_rate = 44100;
    enc_ctx->sample_fmt = aac->sample_fmts[0];
    enc_ctx->bit_rate = 128000;
    enc_ctx->time_base = (AVRational){1, enc_ctx->sample_rate}; 
    out_audio_stream->time_base = enc_ctx->time_base; 
    enc_ctx->frame_size = 1024; 
    
    if (avcodec_open2(enc_ctx, aac, NULL) < 0) return -1;
    avcodec_parameters_from_context(out_audio_stream->codecpar, enc_ctx);

    if (!(out_ctx->oformat->flags & AVFMT_NOFILE)) {
        if (avio_open(&out_ctx->pb, RTMP_URL, AVIO_FLAG_WRITE) < 0) return -1;
    }
    
    if (avformat_write_header(out_ctx, NULL) < 0) return -1;
    printf("Streaming started...\n");

    int64_t a_pts_offset = 0;
    
    AVFrame *frame = av_frame_alloc();           // Decoded frame
    AVFrame *resampled_temp = av_frame_alloc();  // Resampled data temporary buffer
    AVPacket *pkt = av_packet_alloc();           // Input packet
    
    if (!frame || !resampled_temp || !pkt) return -1;
    
    resampled_temp->channel_layout = enc_ctx->channel_layout;
    resampled_temp->format = enc_ctx->sample_fmt;
    resampled_temp->sample_rate = enc_ctx->sample_rate;
    resampled_temp->nb_samples = 4096; 
    if (av_frame_get_buffer(resampled_temp, 0) < 0) return -1;

    AVAudioFifo *fifo = av_audio_fifo_alloc(enc_ctx->sample_fmt, enc_ctx->channels, enc_ctx->frame_size * 2); 
    if (!fifo) return -1;


    while (1) {

        char *audio_path = get_random_audio();
        printf("\n🎵 Now playing: %s\n", audio_path);

        AVFormatContext *audio_ctx = NULL;
        if (avformat_open_input(&audio_ctx, audio_path, NULL, NULL) != 0) continue;
        if (avformat_find_stream_info(audio_ctx, NULL) < 0) { avformat_close_input(&audio_ctx); continue; }
        int a_index = av_find_best_stream(audio_ctx, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
        if (a_index < 0) { avformat_close_input(&audio_ctx); continue; }
        AVStream *in_audio_stream = audio_ctx->streams[a_index];

        AVCodec *dec = avcodec_find_decoder(in_audio_stream->codecpar->codec_id);
        AVCodecContext *dec_ctx = avcodec_alloc_context3(dec);
        avcodec_parameters_to_context(dec_ctx, in_audio_stream->codecpar);
        if (avcodec_open2(dec_ctx, dec, NULL) < 0) return -1;

        SwrContext *swr_ctx = swr_alloc_set_opts(NULL,
            enc_ctx->channel_layout, enc_ctx->sample_fmt, enc_ctx->sample_rate,
            dec_ctx->channel_layout, dec_ctx->sample_fmt, dec_ctx->sample_rate,
            0, NULL);
        if (swr_init(swr_ctx) < 0) return -1;

        int64_t total_duration_in_audio_tb = av_rescale_q(audio_ctx->duration, AV_TIME_BASE_Q, out_audio_stream->time_base);
        
        while (1) {
            if (av_read_frame(video_ctx, pkt) >= 0 && pkt->stream_index == video_stream_index) {
                
                pkt->pts = v_frame_count; 
                pkt->dts = pkt->pts;
                
                pkt->duration = av_rescale_q(pkt->duration, in_video_stream->time_base, out_video_stream->time_base);
                v_frame_count += pkt->duration; 
                
                pkt->stream_index = out_video_stream->index;
                av_interleaved_write_frame(out_ctx, pkt);
                av_packet_unref(pkt); 
            } else {
                av_seek_frame(video_ctx, -1, 0, AVSEEK_FLAG_BACKWARD);
            }

            // --- Audio (Decode, Resample, FIFO, Encode) ---
            if (av_audio_fifo_size(fifo) < 5 * enc_ctx->frame_size) {
                 if (av_read_frame(audio_ctx, pkt) >= 0 && pkt->stream_index == a_index) {
                    if (avcodec_send_packet(dec_ctx, pkt) == 0) { 
                        while (avcodec_receive_frame(dec_ctx, frame) == 0) {
                            
                            // 1. Resample data
                            int out_samples = swr_convert(swr_ctx,
                                resampled_temp->data, resampled_temp->nb_samples, 
                                (const uint8_t **)frame->data, frame->nb_samples);
                            
                            av_frame_unref(frame);

                            // 2.audio resampled into FIFO
                            if (av_audio_fifo_write(fifo, (void **)resampled_temp->data, out_samples) < out_samples) {
                                fprintf(stderr, "Could not write data to FIFO.\n");
                                return -1;
                            }
                        }
                    }
                    av_packet_unref(pkt);
                } else {
                    break; 
                }
            }

        
            if (encode_and_mux_audio(enc_ctx, out_ctx, out_audio_stream, fifo, &a_pts_offset) < 0) return -1;
        }

        // 1. Flush Decoder & Resampler
        avcodec_send_packet(dec_ctx, NULL); // Flush decoder
        while (avcodec_receive_frame(dec_ctx, frame) == 0) {
             int out_samples = swr_convert(swr_ctx, resampled_temp->data, resampled_temp->nb_samples, (const uint8_t **)frame->data, frame->nb_samples);
             av_audio_fifo_write(fifo, (void **)resampled_temp->data, out_samples);
             av_frame_unref(frame);
        }
        
        swr_convert(swr_ctx, resampled_temp->data, resampled_temp->nb_samples, NULL, 0); // Flush resampler
        av_audio_fifo_write(fifo, (void **)resampled_temp->data, av_audio_fifo_size(fifo));
        
        // 2. Encode & Mux remaining audio in FIFO
        while (av_audio_fifo_size(fifo) > 0) {
             if (av_audio_fifo_size(fifo) < enc_ctx->frame_size) {
                 int samples_to_pad = enc_ctx->frame_size - av_audio_fifo_size(fifo);
                 uint8_t *pad_data[enc_ctx->channels];
                 for(int i=0; i < enc_ctx->channels; i++) pad_data[i] = calloc(samples_to_pad, av_get_bytes_per_sample(enc_ctx->sample_fmt));
                 av_audio_fifo_write(fifo, (void **)pad_data, samples_to_pad);
                 for(int i=0; i < enc_ctx->channels; i++) free(pad_data[i]);
             }
             if (encode_and_mux_audio(enc_ctx, out_ctx, out_audio_stream, fifo, &a_pts_offset) < 0) return -1;
        }

        a_pts_offset += total_duration_in_audio_tb;
        swr_free(&swr_ctx);
        avformat_close_input(&audio_ctx);
        avcodec_free_context(&dec_ctx);
    }

    AVPacket *enc_pkt_final = av_packet_alloc();
    if (avcodec_send_frame(enc_ctx, NULL) == 0) {
        while (avcodec_receive_packet(enc_ctx, enc_pkt_final) == 0) {
            enc_pkt_final->pts = av_rescale_q(enc_pkt_final->pts, enc_ctx->time_base, out_audio_stream->time_base) + a_pts_offset;
            enc_pkt_final->dts = enc_pkt_final->pts;
            enc_pkt_final->stream_index = out_audio_stream->index;
            av_interleaved_write_frame(out_ctx, enc_pkt_final);
            av_packet_unref(enc_pkt_final);
        }
    }
    av_packet_free(&enc_pkt_final);
    av_write_trailer(out_ctx);

    av_frame_free(&frame);
    av_frame_free(&resampled_temp);
    av_packet_free(&pkt);
    avcodec_free_context(&enc_ctx);
    avformat_close_input(&video_ctx);
    avio_closep(&out_ctx->pb); 
    avformat_free_context(out_ctx);
    av_audio_fifo_free(fifo);
    free_audio_files(); 
    return 0;
}
