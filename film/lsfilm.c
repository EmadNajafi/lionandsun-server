/* lsfilm.dll: a small door to FFmpeg for Lion and Sun's cinema. One handle
 * reads one track (picture, sound or subtitles) of a film file.
 *
 * FFmpeg (https://ffmpeg.org) is used under the LGPL 2.1 or later; this file
 * is under the same licence. build-ffmpeg.sh builds both. */
#define COBJMACROS
#include <initguid.h>
#include <d3d11.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avstring.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#define API __declspec(dllexport)
#define LSF_VERSION 1
enum { PICTURE = 0, SOUND = 1, SUBS = 2 };

typedef struct {
    AVFormatContext *fmt;
    AVCodecContext *dec;
    AVStream *st;
    AVPacket *pkt;
    AVFrame *frame;
    AVBufferRef *hw;
    struct SwsContext *sws;
    SwrContext *swr;
    AVFrame *nv12;
    float *pcm;
    int pcm_cap;
    int kind, draining, rate, channels, sfmt;
    int64_t start; /* the film's first timestamp, AV_TIME_BASE units */
    char *text;
} Film;

typedef struct {
    int32_t width, height, channels;
    float fps, pixel_aspect;
    int64_t duration_ms;
    char codec[32];
} FilmInfo;

typedef struct {
    int32_t kind, index, channels, is_default, is_text;
    char codec[32], lang[16], title[96];
} FilmTrack;

typedef struct {
    int64_t ms, end_ms;
    /* On the graphics card: the texture, its slice, and a reference to free. */
    void *texture;
    int32_t slice, width, height;
    void *ref;
    /* In memory: NV12, valid until the next call. */
    const uint8_t *y, *uv;
    int32_t y_stride, uv_stride;
    const float *pcm;
    int32_t frames;
    const char *text;
} FilmPiece;

static void put(char *to, int cap, const char *from) { snprintf(to, cap, "%s", from ? from : ""); }

static void err_text(char *err, int cap, const char *what, int code) {
    char b[128] = "";
    if (code) av_strerror(code, b, sizeof b);
    snprintf(err, cap, "%s%s%s", what, code ? ": " : "", b);
}

static enum AVPixelFormat pick(AVCodecContext *c, const enum AVPixelFormat *f) {
    (void)c;
    for (const enum AVPixelFormat *p = f; *p != AV_PIX_FMT_NONE; p++)
        if (*p == AV_PIX_FMT_D3D11) return *p;
    return avcodec_default_get_format(c, f);
}

API int lsf_version(void) { return LSF_VERSION; }

API void lsf_close(Film *f) {
    if (!f) return;
    avcodec_free_context(&f->dec);
    avformat_close_input(&f->fmt);
    av_packet_free(&f->pkt);
    av_frame_free(&f->frame);
    av_frame_free(&f->nv12);
    av_buffer_unref(&f->hw);
    sws_freeContext(f->sws);
    swr_free(&f->swr);
    av_free(f->pcm);
    av_free(f->text);
    av_free(f);
}

/* track: -1 = the best one. device: an ID3D11Device (picture only) or NULL.
 * decode 0: only look at the file. */
API Film *lsf_open(const char *path, int kind, int track, ID3D11Device *device, int decode, char *err, int cap) {
    av_log_set_level(AV_LOG_QUIET);
    Film *f = av_mallocz(sizeof *f);
    if (!f) return NULL;
    f->kind = kind;
    int r = avformat_open_input(&f->fmt, path, NULL, NULL);
    if (r < 0) { err_text(err, cap, "this isn't a film file", r); goto fail; }
    if ((r = avformat_find_stream_info(f->fmt, NULL)) < 0) { err_text(err, cap, "the film file can't be read", r); goto fail; }
    f->start = f->fmt->start_time == AV_NOPTS_VALUE ? 0 : f->fmt->start_time;
    if (!decode) return f;
    static const enum AVMediaType types[] = { AVMEDIA_TYPE_VIDEO, AVMEDIA_TYPE_AUDIO, AVMEDIA_TYPE_SUBTITLE };
    const char *none[] = { "this file has no picture", "this film has no sound", "no subtitles" };
    if (track >= 0 && (track >= (int)f->fmt->nb_streams || f->fmt->streams[track]->codecpar->codec_type != types[kind])) track = -1;
    r = track >= 0 ? track : av_find_best_stream(f->fmt, types[kind], -1, -1, NULL, 0);
    if (r == AVERROR_STREAM_NOT_FOUND) { err_text(err, cap, none[kind], 0); goto fail; }
    if (r < 0) { err_text(err, cap, "this film's format is not supported", r); goto fail; }
    for (unsigned i = 0; i < f->fmt->nb_streams; i++)
        f->fmt->streams[i]->discard = (int)i == r ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    f->st = f->fmt->streams[r];
    const AVCodec *c = avcodec_find_decoder(f->st->codecpar->codec_id);
    if (!c) { snprintf(err, cap, "%s is not supported", avcodec_get_name(f->st->codecpar->codec_id)); goto fail; }
    f->dec = avcodec_alloc_context3(c);
    f->pkt = av_packet_alloc();
    f->frame = av_frame_alloc();
    if (!f->dec || !f->pkt || !f->frame) { err_text(err, cap, "out of memory", 0); goto fail; }
    avcodec_parameters_to_context(f->dec, f->st->codecpar);
    f->dec->pkt_timebase = f->st->time_base;
    f->dec->thread_count = kind == PICTURE ? 0 : 1;
    if (kind == PICTURE && device) {
        f->hw = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
        if (f->hw) {
            AVD3D11VADeviceContext *d = (AVD3D11VADeviceContext *)((AVHWDeviceContext *)f->hw->data)->hwctx;
            ID3D11Device_AddRef(device);
            d->device = device;
            if (av_hwdevice_ctx_init(f->hw) >= 0) {
                f->dec->hw_device_ctx = av_buffer_ref(f->hw);
                f->dec->get_format = pick;
                f->dec->extra_hw_frames = 6; /* pictures we hold while they wait to be shown */
            }
        }
    }
    if ((r = avcodec_open2(f->dec, c, NULL)) < 0) { err_text(err, cap, "the film can't be decoded", r); goto fail; }
    return f;
fail:
    lsf_close(f);
    return NULL;
}

API void lsf_info(Film *f, FilmInfo *o) {
    memset(o, 0, sizeof *o);
    o->duration_ms = f->fmt->duration > 0 ? f->fmt->duration / 1000 : 0;
    o->pixel_aspect = 1;
    if (!f->st) return;
    AVCodecParameters *p = f->st->codecpar;
    o->width = p->width;
    o->height = p->height;
    o->channels = p->ch_layout.nb_channels;
    AVRational sar = av_guess_sample_aspect_ratio(f->fmt, f->st, NULL), fps = f->st->avg_frame_rate;
    if (sar.num > 0 && sar.den > 0) o->pixel_aspect = av_q2d(sar);
    if (fps.num > 0 && fps.den > 0) o->fps = av_q2d(fps);
    put(o->codec, sizeof o->codec, avcodec_get_name(p->codec_id));
}

/* Track i of the file; 0 when there are no more. */
API int lsf_track(Film *f, int i, FilmTrack *o) {
    memset(o, 0, sizeof *o);
    if (i < 0 || i >= (int)f->fmt->nb_streams) return 0;
    AVStream *s = f->fmt->streams[i];
    AVCodecParameters *p = s->codecpar;
    o->index = i;
    o->kind = p->codec_type == AVMEDIA_TYPE_VIDEO && !(s->disposition & AV_DISPOSITION_ATTACHED_PIC) ? PICTURE
            : p->codec_type == AVMEDIA_TYPE_AUDIO ? SOUND : p->codec_type == AVMEDIA_TYPE_SUBTITLE ? SUBS : -1;
    o->channels = p->ch_layout.nb_channels;
    o->is_default = !!(s->disposition & AV_DISPOSITION_DEFAULT);
    const AVCodecDescriptor *d = avcodec_descriptor_get(p->codec_id);
    o->is_text = d && (d->props & AV_CODEC_PROP_TEXT_SUB);
    put(o->codec, sizeof o->codec, avcodec_get_name(p->codec_id));
    AVDictionaryEntry *e = av_dict_get(s->metadata, "language", NULL, 0);
    put(o->lang, sizeof o->lang, e ? e->value : "");
    e = av_dict_get(s->metadata, "title", NULL, 0);
    put(o->title, sizeof o->title, e ? e->value : "");
    return 1;
}

API int lsf_seek(Film *f, int64_t ms) {
    int64_t t = f->start + ms * 1000;
    int r = avformat_seek_file(f->fmt, -1, INT64_MIN, t, t, 0);
    if (r < 0) r = av_seek_frame(f->fmt, -1, t, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(f->dec);
    swr_free(&f->swr); /* drops the sound it still holds */
    f->draining = 0;
    return r;
}

static int64_t to_ms(Film *f, int64_t ts) {
    return ts == AV_NOPTS_VALUE ? -1 : av_rescale_q(ts, f->st->time_base, (AVRational){ 1, 1000 }) - f->start / 1000;
}

/* The next decoded frame: 1, 0 = end, <0 = error. */
static int pull(Film *f) {
    for (int bad = 0;;) {
        int r = avcodec_receive_frame(f->dec, f->frame);
        if (r >= 0) return 1;
        if (r == AVERROR_EOF) return 0;
        if (r != AVERROR(EAGAIN) && ++bad > 200) return r;
        if (f->draining) { if (r != AVERROR(EAGAIN)) continue; return 0; }
        r = av_read_frame(f->fmt, f->pkt);
        if (r < 0) {
            if (r != AVERROR_EOF && !avio_feof(f->fmt->pb) && ++bad <= 200) continue;
            f->draining = 1;
            avcodec_send_packet(f->dec, NULL);
            continue;
        }
        if (f->pkt->stream_index == f->st->index) {
            /* A damaged packet loses a moment, not the film. */
            r = avcodec_send_packet(f->dec, f->pkt);
            if (r < 0 && r != AVERROR(EAGAIN) && ++bad > 200) { av_packet_unref(f->pkt); return r; }
        }
        av_packet_unref(f->pkt);
    }
}

static int picture(Film *f, FilmPiece *o) {
    int r = pull(f);
    if (r <= 0) return r;
    AVFrame *fr = f->frame;
    o->ms = to_ms(f, fr->best_effort_timestamp);
    o->width = fr->width & ~1;
    o->height = fr->height & ~1;
    if (fr->format == AV_PIX_FMT_D3D11) {
        AVFrame *c = av_frame_clone(fr);
        av_frame_unref(fr);
        if (!c) return AVERROR(ENOMEM);
        o->ref = c;
        o->texture = c->data[0];
        o->slice = (int)(intptr_t)c->data[1];
        return 1;
    }
    f->sws = sws_getCachedContext(f->sws, fr->width, fr->height, fr->format, o->width, o->height, AV_PIX_FMT_NV12, SWS_FAST_BILINEAR, NULL, NULL, NULL);
    if (!f->sws) { av_frame_unref(fr); return AVERROR(EINVAL); }
    if (!f->nv12 || f->nv12->width != o->width || f->nv12->height != o->height) {
        av_frame_free(&f->nv12);
        f->nv12 = av_frame_alloc();
        if (f->nv12) {
            f->nv12->format = AV_PIX_FMT_NV12;
            f->nv12->width = o->width;
            f->nv12->height = o->height;
        }
        if (!f->nv12 || av_frame_get_buffer(f->nv12, 0) < 0) { av_frame_free(&f->nv12); av_frame_unref(fr); return AVERROR(ENOMEM); }
    }
    sws_scale(f->sws, (const uint8_t *const *)fr->data, fr->linesize, 0, fr->height, f->nv12->data, f->nv12->linesize);
    av_frame_unref(fr);
    o->y = f->nv12->data[0];
    o->uv = f->nv12->data[1];
    o->y_stride = f->nv12->linesize[0];
    o->uv_stride = f->nv12->linesize[1];
    return 1;
}

static int sound(Film *f, FilmPiece *o) {
    int r = pull(f);
    if (r <= 0) return r;
    AVFrame *fr = f->frame;
    o->ms = to_ms(f, fr->best_effort_timestamp);
    if (!f->swr || f->rate != fr->sample_rate || f->channels != fr->ch_layout.nb_channels || f->sfmt != fr->format) {
        swr_free(&f->swr);
        AVChannelLayout in = { 0 }, out = AV_CHANNEL_LAYOUT_STEREO;
        if (fr->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&in, fr->ch_layout.nb_channels);
        else av_channel_layout_copy(&in, &fr->ch_layout);
        r = swr_alloc_set_opts2(&f->swr, &out, AV_SAMPLE_FMT_FLT, 48000, &in, fr->format, fr->sample_rate, 0, NULL);
        int many = in.nb_channels > 2;
        av_channel_layout_uninit(&in);
        if (r >= 0 && many) {
            /* Speech sits in the centre of surround films: keep it strong. */
            av_opt_set_double(f->swr, "center_mix_level", 1.0, 0);
            av_opt_set_double(f->swr, "surround_mix_level", 0.5, 0);
            av_opt_set_double(f->swr, "rematrix_maxval", 1.6, 0);
        }
        if (r < 0 || (r = swr_init(f->swr)) < 0) { swr_free(&f->swr); av_frame_unref(fr); return r; }
        f->rate = fr->sample_rate;
        f->channels = fr->ch_layout.nb_channels;
        f->sfmt = fr->format;
    }
    int n = swr_get_out_samples(f->swr, fr->nb_samples);
    if (n > f->pcm_cap) {
        av_free(f->pcm);
        f->pcm = av_malloc_array(n, 2 * sizeof(float));
        f->pcm_cap = f->pcm ? n : 0;
        if (!f->pcm) { av_frame_unref(fr); return AVERROR(ENOMEM); }
    }
    uint8_t *out = (uint8_t *)f->pcm;
    n = swr_convert(f->swr, &out, f->pcm_cap, (const uint8_t **)fr->extended_data, fr->nb_samples);
    av_frame_unref(fr);
    if (n < 0) return n;
    o->pcm = f->pcm;
    o->frames = n;
    return 1;
}

static int subtitle(Film *f, FilmPiece *o) {
    for (;;) {
        int r = av_read_frame(f->fmt, f->pkt);
        if (r < 0) return 0;
        int got = 0;
        AVSubtitle s = { 0 };
        if (f->pkt->stream_index == f->st->index && avcodec_decode_subtitle2(f->dec, &s, &got, f->pkt) >= 0 && got) {
            int64_t at = to_ms(f, f->pkt->pts), len = av_rescale_q(f->pkt->duration, f->st->time_base, (AVRational){ 1, 1000 });
            av_freep(&f->text);
            for (unsigned i = 0; i < s.num_rects; i++)
                if (s.rects[i]->ass) {
                    char *t = f->text ? av_asprintf("%s\n%s", f->text, s.rects[i]->ass) : av_strdup(s.rects[i]->ass);
                    av_free(f->text);
                    f->text = t;
                }
            avsubtitle_free(&s);
            av_packet_unref(f->pkt);
            if (f->text) {
                o->ms = at;
                o->end_ms = at + (len > 0 ? len : 4000);
                o->text = f->text;
                return 1;
            }
            continue;
        }
        av_packet_unref(f->pkt);
    }
}

/* The next piece: 1, 0 = end of the film, <0 = error. */
API int lsf_next(Film *f, FilmPiece *o) {
    memset(o, 0, sizeof *o);
    return f->kind == PICTURE ? picture(f, o) : f->kind == SOUND ? sound(f, o) : subtitle(f, o);
}

API void lsf_free_frame(void *ref) {
    AVFrame *f = ref;
    av_frame_free(&f);
}
