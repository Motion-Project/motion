/*
 *    This file is part of Motion.
 *
 *    Motion is free software: you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation, either version 3 of the License, or
 *    (at your option) any later version.
 *
 *    Motion is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with Motion.  If not, see <https://www.gnu.org/licenses/>.
 *
 *
*/

#ifndef _INCLUDE_MOTION_HPP_
#define _INCLUDE_MOTION_HPP_

#include "config.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <syslog.h>
#include <locale.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <signal.h>
#include <limits.h>
#include <errno.h>
#include <assert.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <sys/param.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <stdint.h>
#include <pthread.h>
#include <microhttpd.h>
#include <string>
#include <format>
#include <list>
#include <vector>
#include <queue>
#include <unordered_map>
#include <iostream>
#include <fstream>
#include <regex.h>
#include <dirent.h>
#include <algorithm>
#include <atomic>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <thread>
#include <zlib.h>

#if defined(HAVE_PTHREAD_NP_H)
    #include <pthread_np.h>
#endif

#pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wconversion"
    extern "C" {
        #include <libavformat/avformat.h>
        #include <libavutil/imgutils.h>
        #include <libavutil/mathematics.h>
        #include <libavdevice/avdevice.h>
        #include <libavcodec/avcodec.h>
        #include <libavformat/avio.h>
        #include <libswscale/swscale.h>
        #include <libavutil/avutil.h>
        #include <libavutil/buffer.h>
        #include <libavutil/error.h>
        #include <libavutil/hwcontext.h>
        #include <libavutil/mem.h>
        #include <libavutil/opt.h>
        #include <libavfilter/avfilter.h>
        #include <libavfilter/buffersrc.h>
        #include <libavfilter/buffersink.h>
    }
#pragma GCC diagnostic pop

#ifdef HAVE_V4L2
    #if defined(HAVE_LINUX_VIDEODEV2_H)
        #include <linux/videodev2.h>
    #else
        #include <sys/videoio.h>
    #endif
#endif

#ifdef HAVE_LIBCAM
    #include <libcamera/libcamera.h>
    #define LIBCAMVER (LIBCAMERA_VERSION_MAJOR * 1000000)+(LIBCAMERA_VERSION_MINOR* 1000) + LIBCAMERA_VERSION_PATCH
#else
    #define LIBCAMVER 0
#endif

class cls_motapp;
class cls_camera;
class cls_allcam;
class cls_schedule;
class cls_sound;
class cls_algsec;
class cls_alg;
class cls_config;
class cls_dbse;
class cls_draw;
class cls_log;
class cls_movie;
class cls_netcam;
class cls_picture;
class cls_rotate;
class cls_v4l2cam;
class cls_convert;
class cls_libcam;
class cls_webu;
class cls_webu_ans;
class cls_webu_file;
class cls_webu_json;
class cls_webu_text;
class cls_webu_mpegts;
class cls_webu_post;
class cls_webu_common;
class cls_webu_stream;

enum MOTION_SIGNAL {
    MOTION_SIGNAL_NONE,
    MOTION_SIGNAL_ALARM,
    MOTION_SIGNAL_USR1,
    MOTION_SIGNAL_SIGHUP,
    MOTION_SIGNAL_SIGTERM
};

enum DEVICE_STATUS {
    STATUS_CLOSED,   /* Device is closed */
    STATUS_INIT,     /* First time initialize */
    STATUS_OPENED    /* Successfully started the device */
};
enum PARM_CAT{
    PARM_CAT_00     /* system */
    ,PARM_CAT_01    /* camera */
    ,PARM_CAT_02    /* source */
    ,PARM_CAT_03    /* image */
    ,PARM_CAT_04    /* overlay */
    ,PARM_CAT_05    /* method */
    ,PARM_CAT_06    /* masks */
    ,PARM_CAT_07    /* detect */
    ,PARM_CAT_08    /* scripts */
    ,PARM_CAT_09    /* picture */
    ,PARM_CAT_10    /* movies */
    ,PARM_CAT_11    /* timelapse */
    ,PARM_CAT_12    /* pipes */
    ,PARM_CAT_13    /* webcontrol */
    ,PARM_CAT_14    /* streams */
    ,PARM_CAT_15    /* database */
    ,PARM_CAT_16    /* sql */
    ,PARM_CAT_17    /* tracking */
    ,PARM_CAT_18    /* sound */
    ,PARM_CAT_MAX
};
enum PARM_PCAT {        /* The params categories*/
    PARM_PCAT_MIN       /* Minimum params category*/
    ,PARM_PCAT_SCH      /* schedule_params */
    ,PARM_PCAT_CLN      /* cleandir_params */
    ,PARM_PCAT_V4L2     /* v4l2_params */
    ,PARM_PCAT_NET      /* netcam_params */
    ,PARM_PCAT_NETH     /* netcam_high_params */
    ,PARM_PCAT_LIB      /* libcam_params */
    ,PARM_PCAT_SEC      /* secondary_params */
    ,PARM_PCAT_ACAM     /* stream_allcam_params */
    ,PARM_PCAT_ACTS     /* webcontrol_actions */
    ,PARM_PCAT_HDR      /* webcontrol_headers */
    ,PARM_PCAT_SND      /* snd_params */
    ,PARM_PCAT_MOVIE    /* movie_params */
    ,PARM_PCAT_TLSP     /* timelapse_params */
    ,PARM_PCAT_MPEGTS   /* stream_mpegts_params */
    ,PARM_PCAT_STREAM   /* stream_mpegts_params */
    ,PARM_PCAT_TEXT     /* text_params */
    ,PARM_PCAT_MAX      /* Maximum params category*/
};
enum PARM_TYP{
    PARM_TYP_STRING
    , PARM_TYP_INT
    , PARM_TYP_LIST     /* This is a character list.  e.g. hourly,daily,weekly code looks for the exact string match*/
    , PARM_TYP_INTLIST  /* This is an int with a description e.g. 01-whatever.  Code uses 01*/
    , PARM_TYP_BOOL
    , PARM_TYP_FLOAT
    , PARM_TYP_ARRAY
    , PARM_TYP_PARAMS
};
enum PARM_LVL{
    PARM_LVL_00     = 0     /*Webcontrol Always Available Parameters*/
    ,PARM_LVL_01    = 1     /*Webcontrol Limited Parameters */
    ,PARM_LVL_02    = 2     /*Webcontrol Advanced Parameters*/
    ,PARM_LVL_03    = 3     /*Webcontrol Scripts Parameters*/
    ,PARM_LVL_04    = 4     /*Webcontrol Restricted Parameters*/
    ,PARM_LVL_99    = 99    /*Webcontrol Never Available Parameters*/
};
enum PARM_CHG{  /*Method to apply webcontrol changes to parameter*/
    PARM_CHG_COPY       = 0 /* Copy the new value to cfg to apply new value*/
    ,PARM_CHG_CODE      = 1 /* A specific procedure is written to apply new values */
    ,PARM_CHG_RESTART   = 2 /* Restart of the thread is required*/
};
enum PARM_ACT{
    PARM_ACT_DFLT
    , PARM_ACT_SET
    , PARM_ACT_GET
    , PARM_ACT_LIST
};
enum PARM_SRC{
    PARM_SRC_USER
    , PARM_SRC_SYS
};

struct ctx_stream_data {
    u_char  *jpg_data;  /* Image compressed as JPG */
    int     jpg_sz;     /* The number of bytes for jpg */
    int     consumed;   /* Bool for whether the jpeg data was consumed*/
    u_char  *img_data;  /* The base data used for image */
    int     jpg_cnct;   /* Counter of the number of jpg connections*/
    int     ts_cnct;    /* Counter of the number of mpegts connections */
    int     all_cnct;   /* Counter of the number of all camera connections */
};

struct ctx_stream {
    pthread_mutex_t  mutex;
    ctx_stream_data  norm;       /* Copy of the image to use for web stream*/
    ctx_stream_data  sub;        /* Copy of the image to use for web stream*/
    ctx_stream_data  motion;     /* Copy of the image to use for web stream*/
    ctx_stream_data  source;     /* Copy of the image to use for web stream*/
    ctx_stream_data  secondary;  /* Copy of the image to use for web stream*/
};

class cls_motapp {
    public:
        cls_motapp();
        ~cls_motapp();

        std::vector<cls_camera*>    cam_list;
        std::vector<cls_sound*>     snd_list;
        std::vector<cls_webu*>      webu_list;

        bool    reload_all;
        std::atomic<bool> cam_add;
        std::atomic<int> cam_delete;
        int     cam_cnt;
        int     snd_cnt;
        int     webu_cnt;

        int     argc;
        char    **argv;
        std::string pause_user;

        cls_config          *conf_src;
        cls_config          *cfg;
        cls_dbse            *dbse;
        cls_schedule        *schedule;

        pthread_mutex_t     mutex_camlst;       /* Lock the list of cams while adding/removing */
        pthread_mutex_t     mutex_post;         /* mutex to allow for processing of post actions*/
        #ifdef HAVE_LIBCAM
            std::unique_ptr<libcamera::CameraManager>   libcam_mgr;
            bool    libcam_mgr_started;
        #endif
        void signal_process();
        bool check_devices();
        void check_restart();
        void init(int p_argc, char *p_argv[]);
        void deinit();
        void camera_add();
        void camera_delete();

    private:
        void pid_write();
        void pid_remove();
        void daemon();
        void av_init();
        void av_deinit();
        void ntc();
        void watchdog(uint camindx);
        void init_webu();
        void init_libcam();
};

#endif /* _INCLUDE_MOTION_HPP_ */
