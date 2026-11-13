#ifndef DLCODEC_H
#define DLCODEC_H

#include <stdio.h>
#include <inttypes.h>

extern "C" {
    #include <mpeg2dec/mpeg2.h>
    #include <a52dec/a52.h>
    #include <a52dec/mm_accel.h>
#ifdef HAVE_FFMPEG
    #include <libavcodec/avcodec.h>
    #include <libavutil/imgutils.h>
    #include <libavformat/avformat.h>
    #include <libavutil/channel_layout.h>
    #include <libswresample/swresample.h>
#endif
}
#include <mpg123.h>

#include "dlutil.h"
#include "dlformat.h"

/* decoder data types */
typedef struct {
    size_t size;            /* in bytes, for video and audio alike */
    sts_t timestamp;
    unsigned long long decode_time;
    unsigned long long render_time;
} decode_t;


/* virtual base class for decoders */
class dldecode
{
public:
    dldecode();
    virtual ~dldecode();

    virtual int attach(dlformat *format);
    virtual bool atend();
    virtual decode_t decode(unsigned char *buffer, size_t bufsize) = 0;

    /* true once the last pass through the input has been read */
    virtual bool finished() { return format->finished(); }

    /* verbose level */
    void set_verbose(int v) { verbose = v; }

protected:
    /* data source */
    dlformat *format;

    /* timestamp variables */
    sts_t timestamp;
    sts_t last_sts;
    int frames_since_pts;

    /* verbose level */
    int verbose;

    /* 3:2 pulldown, where each picture is shown for two or three fields of the output */
    bool weave_pulldown(const unsigned char *const data[3], const int linesize[3], long long pts, bool repeat, bool top_first, bool progressive, unsigned char *buffer, int *slot, sts_t *sts);
    bool pulldown;
    int fields_left;        /* fields the picture last decoded has still to give */
    sts_t field_sts;        /* time of the next field of the output, -1 until known */
    long long field_pts;    /* the last timestamp a picture came with */
    sts_t frame_sts;        /* time of the last frame of the output, -1 before the first */
    sts_t pts_shift;        /* added to the timestamps to keep the frames a whole number of frames apart */
    bool field_start;       /* the next picture is the first, or the first after a discontinuity */

public: /* yes public, we're not designing a type library here */
    /* video parameters */
    int width;
    int height;
    bool interlaced;
    float framerate;
    pixelformat_t pixelformat;

    /* audio parameters, the decoded sample frames are this many channels of 16-bit samples */
    int channels;

    /* decoder debug */
public:
    virtual const char *description() { return "unknown"; }

    /* interactive debug */
    virtual void set_field_order(int top_field_first);
    virtual void set_blank_field(int order);

protected:
    int top_field_first;
    int blank_field;
};

/* yuv class */
class dlyuv : public dldecode
{
public:
    dlyuv();
    virtual ~dlyuv();

    /* yuv specific options */
    void set_lumaonly(int l) { lumaonly = l; }
    void set_imagesize(const char *s) { imagesize = s; }
    void set_fourcc(const char *f) { fourcc = f; }
    void set_frame_range(unsigned first, unsigned num, unsigned c) { firstframe = first; loopframes = num; count = c; }

    virtual int attach(dlformat *format);
    virtual bool atend();
    virtual decode_t decode(unsigned char *buffer, size_t bufsize);
    virtual bool finished();

public:
    virtual const char *description() { return "yuv"; }

private:
    unsigned maxframes;

    /* the loop of frames to play, loopframes is zero to play the whole input */
    unsigned firstframe;
    unsigned loopframes;
    unsigned loopframe;     /* frames played in this pass through the loop */
    unsigned count;         /* passes through the loop before the input ends, zero to loop forever */
    unsigned passes;

    /* buffer variables */
    size_t size;
    unsigned char *data;

    /* display parameters */
    int lumaonly;
    const char *imagesize;
    const char *fourcc;
};

/* libmpeg2 class */
class dlmpeg2 : public dldecode
{
public:
    dlmpeg2();
    ~dlmpeg2();

    virtual int attach(dlformat *format);
    virtual decode_t decode(unsigned char *buffer, size_t bufsize);

public:
    virtual const char *description() { return "mpeg2"; }

protected:
    /* libmpeg2 variables */
    mpeg2dec_t *mpeg2dec;
    const mpeg2_info_t *info;

    /* the picture last decoded, which libmpeg2 keeps until it is parsed again */
    const unsigned char *held[3];
    bool held_progressive;
    bool repeat_seen;       /* a picture with a repeated field has been reported */
};

/* pcm class */
class dlpcm : public dldecode
{
public:
    dlpcm();
    ~dlpcm();

    virtual int attach(dlformat *format);
    virtual decode_t decode(unsigned char *buffer, size_t bufsize);

public:
    virtual const char *description() { return "pcm"; }

protected:
    size_t audio_packet_size;
    int number_channels;
    int bits_per_sample;
    unsigned char *pkt;
    const unsigned char *start, *end;
};

/* mpg123 class */
class dlmpg123 : public dldecode
{
public:
    dlmpg123();
    ~dlmpg123();

    virtual int attach(dlformat *format);
    virtual decode_t decode(unsigned char *frame, size_t size);

public:
    virtual const char *description() { return "mpeg1"; }

private:
    /* mpg123 variables */
    mpg123_handle *m;
    int ret;
};

/* liba52 class */
class dlliba52 : public dldecode
{
public:
    dlliba52();
    ~dlliba52();

    virtual int attach(dlformat *format);
    virtual decode_t decode(unsigned char *frame, size_t size);

public:
    virtual const char *description() { return "mpeg2 ac3"; }

private:
    /* liba52 variables */
    a52_state_t *a52_state;
    sample_t *sample;
    int ac3_length;
    unsigned char *ac3_frame;
    size_t ac3_size;
    int16_t *ac3_block;

    /* transport stream variables */
    int frames_since_pts;

};

/* ffmpeg classes */
#ifdef HAVE_FFMPEG
class dlffvideo : public dldecode
{
public:
    dlffvideo();
    dlffvideo(enum AVCodecID id);
    ~dlffvideo();

    void init();
    virtual int attach(dlformat *format);
    virtual decode_t decode(unsigned char *buffer, size_t bufsize);

protected:
    bool weave_field(unsigned char *buffer);

public:
    virtual const char *description() { return codeccontext->codec->name; }

protected:
    /* ffmpeg variables */
    enum AVCodecID codecid;
    AVCodecParserContext *parser;
    AVCodecContext *codeccontext;
    AVFrame *frame;
    AVPacket *packet;

    /* data buffer */
    size_t size;
    const unsigned char *ptr;
    int got_frame;
    int draining;           /* 1 at the end of the input, 2 once the decoder has been told */
    bool restarting;        /* the decoder is being drained at a discontinuity, and is then reset */
    bool snap;              /* the next picture is the first after a discontinuity, to be put on the frame grid */

    /* field coding, where each picture is one field and two are woven into a frame */
    bool fields;
    int first_field;        /* parity of the first field of each frame, 1 for top, -1 until known */
    bool pending;           /* the first field of the frame has been written */
    long long pending_pts;  /* timestamp of the first field */

    /* looking for 3:2 pulldown */
    bool pulldown_warned;   /* the stream started pulldown after it was taken as progressive */
    AVFrame *probed;        /* the second picture decoded when looking for pulldown */

    /* error string */
    char *errorstring;
};

/* compressed audio, decoded to the stereo 16-bit 48kHz the other audio decoders give */
class dlffaudio : public dldecode
{
public:
    dlffaudio(enum AVCodecID id);
    ~dlffaudio();

    virtual int attach(dlformat *format);
    virtual decode_t decode(unsigned char *buffer, size_t bufsize);

public:
    virtual const char *description() { return codeccontext? codeccontext->codec->name : avcodec_get_name(codecid); }

protected:
    int receive_frame();
    void reset();
    int setup_resampler();

    /* ffmpeg variables */
    enum AVCodecID codecid;
    AVCodecParserContext *parser;
    AVCodecContext *codeccontext;
    AVFrame *frame;
    AVPacket *packet;
    int got_frame;

    /* resampler to 48kHz 16-bit stereo, and the input it was set up for */
    SwrContext *swr;
    AVChannelLayout swr_layout;
    int swr_rate;
    int swr_format;

    /* data buffer, and the pts of the part of it not yet given to the parser */
    size_t size;
    const unsigned char *ptr;
    long long buf_pts;

    /* output samples since the last timestamp from the decoder */
    long long samples_since_pts;

    /* error string */
    char *errorstring;
};

class dlffmpeg : public dldecode
{
public:
    dlffmpeg();
    ~dlffmpeg();

    virtual int attach(dlformat *format);
    virtual decode_t decode(unsigned char *buffer, size_t bufsize);

protected:
    bool weave_field(unsigned char *buffer);

public:
    virtual const char *description() { return codeccontext->codec->name; }

protected:
    /* ffmpeg variables */
    AVFormatContext *formatcontext;
    AVCodecContext *codeccontext;
    AVFrame *frame;
    AVPacket *packet;
    int stream_index;
    uint8_t *image[4];
    int linesizes[4];

    /* error string */
    char *errorstring;
};
#endif // HAVE_FFMPEG

#endif
