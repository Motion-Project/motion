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

#include "motion.hpp"
#include "util.hpp"
#include "i18n.hpp"
#include "logger.hpp"
#include "camera.hpp"
#include "conf.hpp"
#include "rotate.hpp"
#include "netcam.hpp"
#include "movie.hpp"

static void *netcam_handler(void *arg)
{
    ((cls_netcam *)arg)->handler();
    return nullptr;
}

enum AVPixelFormat netcam_getfmt_vaapi(AVCodecContext *avctx, const enum AVPixelFormat *pix_fmts)
{
    const enum AVPixelFormat *p;
    (void)avctx;

    for (p = pix_fmts; *p != -1; p++) {
        if (*p == AV_PIX_FMT_VAAPI) {
            return *p;
        }
    }

    MOTION_LOG(ERR, NO_ERRNO,_("Failed to get vaapi pix format"));
    return AV_PIX_FMT_NONE;
}

enum AVPixelFormat netcam_getfmt_cuda(AVCodecContext *avctx, const enum AVPixelFormat *pix_fmts)
{
    const enum AVPixelFormat *p;
    (void)avctx;

    for (p = pix_fmts; *p != -1; p++) {
        if (*p == AV_PIX_FMT_CUDA) return *p;
    }

    MOTION_LOG(ERR, NO_ERRNO,_("Failed to get cuda pix format"));
    return AV_PIX_FMT_NONE;
}

enum AVPixelFormat netcam_getfmt_drm(AVCodecContext *avctx, const enum AVPixelFormat *pix_fmts)
{
    const enum AVPixelFormat *p;
    (void)avctx;

    for (p = pix_fmts; *p != -1; p++) {
        if (*p == AV_PIX_FMT_DRM_PRIME) return *p;
    }

    MOTION_LOG(ERR, NO_ERRNO,_("Failed to get drm pix format"));
    return AV_PIX_FMT_NONE;
}

int netcam_interrupt(void *ctx)
{
    cls_netcam *netcam = (cls_netcam *)ctx;

    if (netcam->handler_stop) {
        netcam->interrupted = true;
        return true;
    }

    if (netcam->status == NETCAM_CONNECTED) {
        return false;
    } else if (netcam->status == NETCAM_READINGIMAGE) {
        clock_gettime(CLOCK_MONOTONIC, &netcam->icur_tm);
        if ((netcam->icur_tm.tv_sec -
             netcam->ist_tm.tv_sec ) > netcam->idur){
            if (netcam->cam->finish == false) {
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:Camera reading (%s) timed out")
                    , netcam->cameratype.c_str(), netcam->camera_name.c_str());
            }
            netcam->interrupted = true;
            return true;
        } else{
            return false;
        }
    } else {
        /* This is for NOTCONNECTED and RECONNECTING status.  We give these
         * options more time because all the ffmpeg calls that are inside the
         * connect function will use the same start time.  Otherwise we
         * would need to reset the time before each call to a ffmpeg function.
        */
        clock_gettime(CLOCK_MONOTONIC, &netcam->icur_tm);
        if ((netcam->icur_tm.tv_sec - netcam->ist_tm.tv_sec ) > netcam->idur){
            if (netcam->cam->finish == false) {
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:Camera (%s) timed out")
                    , netcam->cameratype.c_str(), netcam->camera_name.c_str());
            }
            netcam->interrupted = true;
            return true;
        } else{
            return false;
        }
    }

    /* should not be possible to get here */
    return false;
}

bool netcam_filelist_cmp(const ctx_filelist_item &a, const ctx_filelist_item &b)
{
    return a.filenm < b.filenm;
}

void cls_netcam::filelist_load()
{
    DIR             *d;
    struct dirent   *dir_ent;
    struct stat     sbuf;
    ctx_filelist_item fileitm;
    int             retcd;
    size_t          chkloc;

    filenbr++;
    if ((filenbr == (int)filelist.size()) ||
        (path == "")) {
        filelist.clear();
        retcd = stat(filedir.c_str(), &sbuf);
        if ((sbuf.st_mode & S_IFREG ) && (retcd == 0)) {
            MOTION_LOG(DBG, NO_ERRNO
                , _("File specified: %s"),filedir.c_str());
            fileitm.fullnm = filedir;
            chkloc = fileitm.fullnm.find_last_of("/");
            if (chkloc == std::string::npos) {
                fileitm.filenm = fileitm.fullnm;
            } else {
                fileitm.filenm = fileitm.fullnm.substr(chkloc+1);
            }
            chkloc = fileitm.filenm.find_last_of(".");
            if (chkloc == std::string::npos) {
                fileitm.displaynm = fileitm.filenm;
            } else {
                fileitm.displaynm = fileitm.filenm.substr(0,chkloc);
            }
            filelist.push_back(fileitm);
        } else if ((sbuf.st_mode & S_IFDIR ) && (retcd == 0)) {
            MOTION_LOG(DBG, NO_ERRNO
                , _("Directory specified: %s"),filedir.c_str());
            d = opendir(filedir.c_str());
            if (d != NULL) {
                while ((dir_ent=readdir(d)) != NULL) {
                    fileitm.fullnm = filedir;
                    fileitm.fullnm += dir_ent->d_name;
                    fileitm.filenm = dir_ent->d_name;
                    chkloc = fileitm.filenm.find_last_of(".");
                    if (chkloc == std::string::npos) {
                        fileitm.displaynm = fileitm.filenm;
                    } else {
                        fileitm.displaynm = fileitm.filenm.substr(0,chkloc);
                    }
                    retcd = stat(fileitm.fullnm.c_str(), &sbuf);
                    if ((sbuf.st_mode & S_IFREG) && (retcd == 0)) {
                        filelist.push_back(fileitm);
                    }
                }
            } else {
                MOTION_LOG(DBG, SHOW_ERRNO
                    , _("Directory did not open: %s"),filedir.c_str());
            }
            closedir(d);
            std::sort(filelist.begin()
                , filelist.end()
                , netcam_filelist_cmp);
        }
        filenbr = 0;
    }
    if (filelist.size() == 0) {
        MOTION_LOG(INF, NO_ERRNO
            , _("Directory/file not found: %s"), filedir.c_str());
    } else {
        path = filelist[(uint)filenbr].fullnm;
    }
    MOTION_LOG(DBG, NO_ERRNO
            , _("Netcam Path: %s"),path.c_str());

}

void cls_netcam::check_buffsize(netcam_buff_ptr buff, size_t numbytes)
{
    int min_size_to_alloc;
    int real_alloc;
    uint new_size;

    if ((buff->size - buff->used) >= numbytes) {
        return;
    }

    min_size_to_alloc = (int)(numbytes - (buff->size - buff->used));
    real_alloc = ((min_size_to_alloc / NETCAM_BUFFSIZE) * NETCAM_BUFFSIZE);

    if ((min_size_to_alloc - real_alloc) > 0) {
        real_alloc += NETCAM_BUFFSIZE;
    }

    new_size = (uint)buff->size + (uint)real_alloc;

    buff->ptr =(char*) myrealloc(buff->ptr, new_size,"check_buf_size");
    buff->size = new_size;
}

char *cls_netcam::url_match(regmatch_t m, const char *input)
{
    char *match = NULL;
    int len;

    if (m.rm_so != -1) {
        len = m.rm_eo - m.rm_so;
        if (len > 0) {
            if ((match =(char*) mymalloc(uint(len + 1))) != NULL) {
                strncpy(match, input + m.rm_so, (uint)len);
                match[len] = '\0';
            }
        }
    }

    return match;
}

void cls_netcam::url_invalid(ctx_url *parse_url)
{
    MOTION_LOG(ERR, NO_ERRNO,_("Invalid URL.  Can not parse values."));

    parse_url->port = 0;
    parse_url->host = "????";
    parse_url->service = "????";
    parse_url->path = "INVALID";
    parse_url->userpass = "INVALID";

}

void cls_netcam::url_parse(ctx_url *parse_url, std::string text_url)
{
    char *s;
    int i, retcd;
    std::string regstr;

    regex_t pattbuf;
    regmatch_t matches[10];

    if (text_url.substr(0,4) == "file") {
        regstr = "(file)://(((.*):(.*))@)?([/:])?(:([0-9]+))?($|(/[^*]*))";
    } else if (text_url.substr(0,4) == "v4l2") {
        regstr = "(v4l2)://(((.*):(.*))@)?([/:])?(:([0-9]+))?($|(/[^*]*))";
    } else {
        regstr = "(.*)://(((.*):(.*))@)?"
            "([^/:]|[-_.a-z0-9]+)(:([0-9]+))?($|(/[^*]*))";
    }

    parse_url->host = "";
    parse_url->path = "";
    parse_url->port = 0;
    parse_url->service = "";
    parse_url->userpass = "";

    retcd = regcomp(&pattbuf, regstr.c_str(), REG_EXTENDED | REG_ICASE);
    if (retcd != 0) {
        url_invalid(parse_url);
        return;
    }

    retcd = regexec(&pattbuf, text_url.c_str(), 10, matches, 0);
    if (retcd == REG_NOMATCH) {
        regfree(&pattbuf);
        url_invalid(parse_url);
        return;
    }

    for (i = 0; i < 10; i++) {
        if ((s = url_match(matches[i], text_url.c_str())) != NULL) {
            //MOTION_LOG(DBG, NO_ERRNO, "Parse case %d data %s", i, s);
            switch (i) {
            case 1:
                parse_url->service = s;
                break;
            case 3:
                parse_url->userpass = s;
                break;
            case 6:
                parse_url->host = s;
                break;
            case 8:
                parse_url->port = atoi(s);
                break;
            case 9:
                parse_url->path = s;
                break;
                /* Other components ignored */
            default:
                break;
            }
            free(s);
        }
    }

    if (((parse_url->port == 0) && (parse_url->service != "")) ||
        ((parse_url->port > 65535) && (parse_url->service!= ""))) {
        if (parse_url->service == "http") {
            parse_url->port = 80;
        } else if (parse_url->service == "https") {
            parse_url->port = 443;
        } else if (parse_url->service == "ftp") {
            parse_url->port = 21;
        } else if (parse_url->service == "rtmp") {
            parse_url->port = 1935;
        } else if (parse_url->service == "rtsp") {
            parse_url->port = 554;
        }
        if (parse_url->port != 0) {
            MOTION_LOG(INF, NO_ERRNO
                , _("Using port number %d"), parse_url->port);
        }
    }

    regfree(&pattbuf);
}

void cls_netcam::free_pkt()
{
    av_packet_free(&packet_recv);
    packet_recv = nullptr;
}

int cls_netcam::check_pixfmt()
{
    int retcd = -1;
    if (((enum AVPixelFormat)frame->format == AV_PIX_FMT_YUV420P) ||
        ((enum AVPixelFormat)frame->format == AV_PIX_FMT_YUVJ420P)) {
        retcd = 0;
    }
    return retcd;
}

void cls_netcam::pktarray_free()
{
    int indx;
    pthread_mutex_lock(&mutex_pktarray);
        if (pktarray_size > 0) {
            for(indx = 0; indx < pktarray_size; indx++) {
                av_packet_free(&pktarray[indx].packet);
                pktarray[indx].packet = NULL;
            }
        }
        myfree(pktarray);
        pktarray_size = 0;
        pktarray_index = -1;
    pthread_mutex_unlock(&mutex_pktarray);
}

void cls_netcam::context_null()
{
    swsctx          = nullptr;
    swsframe_in     = nullptr;
    swsframe_out    = nullptr;
    frame           = nullptr;
    codec_context   = nullptr;
    format_context  = nullptr;
    transfer_format = nullptr;
    hw_device_ctx   = nullptr;
}

void cls_netcam::context_close()
{
    if (swsctx          != nullptr) sws_freeContext(swsctx);
    if (swsframe_in     != nullptr) av_frame_free(&swsframe_in);
    if (swsframe_out    != nullptr) av_frame_free(&swsframe_out);
    if (frame           != nullptr) av_frame_free(&frame);
    if (pktarray        != nullptr) pktarray_free();
    if (codec_context   != nullptr) avcodec_free_context(&codec_context);
    if (format_context  != nullptr) avformat_close_input(&format_context);
    if (transfer_format != nullptr) avformat_close_input(&transfer_format);
    if (hw_device_ctx   != nullptr) av_buffer_unref(&hw_device_ctx);
    context_null();
}

void cls_netcam::pktarray_resize()
{
    /* This is called from next and is on the motion loop thread
     * The mutex is locked around the call to this function.
    */

    /* Remember that this is a ring and we have two threads chasing around it
     * the ffmpeg is writing out of this ring while we are filling it up.  "Bad"
     * things will occur if the "add" thread catches up with the "write" thread.
     * We need this ring to be big enough so they don't collide.
     * The alternative is that we'd need to make a copy of the entire packet
     * array in the ffmpeg module and do our writing from that copy.  The
     * downside is that is a lot to be copying around for each image we want
     * to write out.  And putting a mutex on the array during adding function would
     * slow down the capture thread to the speed of the writing thread.  And that
     * writing thread operates at the user specified FPS which could be really slow
     * ...So....make this array big enough so we never catch our tail.  :)
     */

    int64_t         idnbr_last, idnbr_first;
    int             indx;
    ctx_packet_item *tmp;
    int             newsize;

    if (high_resolution) {
        idnbr_last = cam->imgs.image_ring[cam->imgs.ring_out].idnbr_high;
        idnbr_first = cam->imgs.image_ring[cam->imgs.ring_in].idnbr_high;
    } else {
        idnbr_last = cam->imgs.image_ring[cam->imgs.ring_out].idnbr_norm;
        idnbr_first = cam->imgs.image_ring[cam->imgs.ring_in].idnbr_norm;
    }

    if (passthrough == false) {
        return;
    }

    /* The 30 is arbitrary */
    /* Double the size plus double last diff so we don't catch our tail */
    newsize =(int)(((idnbr_first - idnbr_last) * 1 ) +
        ((idnbr - idnbr_last ) * 2));
    if (newsize < 30) {
        newsize = 30;
    }

    pthread_mutex_lock(&mutex_pktarray);
        if ((pktarray_size < newsize) ||  (pktarray_size < 30)) {
            tmp =(ctx_packet_item*) mymalloc((uint)newsize * sizeof(ctx_packet_item));
            if (pktarray_size > 0 ) {
                memcpy(tmp, pktarray, sizeof(ctx_packet_item) * (uint)pktarray_size);
            }
            for(indx = pktarray_size; indx < newsize; indx++) {
                tmp[indx].packet = nullptr;
                tmp[indx].packet = mypacket_alloc(tmp[indx].packet);
                tmp[indx].idnbr = 0;
                tmp[indx].iskey = false;
                tmp[indx].iswritten = false;
            }

            myfree(pktarray);
            pktarray = tmp;
            pktarray_size = newsize;

            MOTION_LOG(INF, NO_ERRNO
                , _("%s:Resized packet array to %d")
                , cameratype.c_str(), newsize);
        }
    pthread_mutex_unlock(&mutex_pktarray);
}

void cls_netcam::pktarray_add()
{
    int indx_next;
    int retcd;
    char errstr[128];

    pthread_mutex_lock(&mutex_pktarray);

        if (pktarray_size == 0) {
            pthread_mutex_unlock(&mutex_pktarray);
            return;
        }

        /* Recall pktarray_size is one based but pktarray is zero based */
        if (pktarray_index == (pktarray_size-1)) {
            indx_next = 0;
        } else {
            indx_next = pktarray_index + 1;
        }

        pktarray[indx_next].idnbr = idnbr;

        av_packet_free(&pktarray[indx_next].packet);
        pktarray[indx_next].packet = nullptr;
        pktarray[indx_next].packet = mypacket_alloc(pktarray[indx_next].packet);

        retcd = av_packet_ref(pktarray[indx_next].packet, packet_recv);
        if ((interrupted) || (retcd < 0)) {
            av_strerror(retcd, errstr, sizeof(errstr));
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:av_copy_packet:%s ,Interrupt:%s")
                ,cameratype.c_str()
                ,errstr, interrupted ? _("true"):_("false"));
            av_packet_free(&pktarray[indx_next].packet);
            pktarray[indx_next].packet = nullptr;
        }

        if (pktarray[indx_next].packet->flags & AV_PKT_FLAG_KEY) {
            pktarray[indx_next].iskey = true;
        } else {
            pktarray[indx_next].iskey = false;
        }
        pktarray[indx_next].iswritten = false;

        pktarray_index = indx_next;
    pthread_mutex_unlock(&mutex_pktarray);
}

int cls_netcam::decode_sw()
{
    int retcd;
    char errstr[128];

    retcd = avcodec_receive_frame(codec_context, frame);
    if ((interrupted) || (handler_stop) || (retcd < 0)) {
        if (retcd == AVERROR(EAGAIN)) {
            retcd = 0;
        } else if (retcd == AVERROR_INVALIDDATA) {
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:Ignoring packet with invalid data")
                ,cameratype.c_str());
            retcd = 0;
        } else if (retcd < 0) {
            av_strerror(retcd, errstr, sizeof(errstr));
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:Rec frame error:%s")
                    ,cameratype.c_str(), errstr);
            retcd = -1;
        } else {
            retcd = -1;
        }
        return retcd;
    }

    return 1;
}

int cls_netcam::decode_vaapi()
{
    int retcd;
    char errstr[128];
    AVFrame *hw_frame = nullptr;

    hw_frame = av_frame_alloc();

    retcd = av_hwframe_get_buffer(codec_context->hw_frames_ctx, hw_frame, 0);
    if (retcd < 0) {
        MOTION_LOG(INF, NO_ERRNO
            , _("%s:Error getting hw frame buffer")
            , cameratype.c_str());
        av_frame_free(&hw_frame);
        return -1;
    }

    retcd = avcodec_receive_frame(codec_context, hw_frame);
    if ((interrupted) || (handler_stop) || (retcd < 0)) {
        if (retcd == AVERROR(EAGAIN)) {
            retcd = 0;
        } else if (retcd == AVERROR_INVALIDDATA) {
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:Ignoring packet with invalid data")
                ,cameratype.c_str());
            retcd = 0;
        } else if (retcd < 0) {
            av_strerror(retcd, errstr, sizeof(errstr));
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:Rec frame error:%s")
                    ,cameratype.c_str(), errstr);
            retcd = -1;
        } else {
            retcd = -1;
        }
        av_frame_free(&hw_frame);
        return retcd;
    }

    retcd = av_hwframe_transfer_data(frame, hw_frame, 0);
    if (retcd < 0) {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Error transferring HW decoded to system memory")
            ,cameratype.c_str());
        av_frame_free(&hw_frame);
        return -1;
    }
    av_frame_free(&hw_frame);

    return 1;
}

int cls_netcam::decode_cuda()
{
    int retcd;
    char errstr[128];
    AVFrame *hw_frame = nullptr;

    hw_frame = av_frame_alloc();

    retcd = avcodec_receive_frame(codec_context, hw_frame);
    if ((interrupted) || (handler_stop) || (retcd < 0) ){
        if (retcd == AVERROR(EAGAIN)){
            retcd = 0;
        } else if (retcd == AVERROR_INVALIDDATA) {
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:Ignoring packet with invalid data")
                ,cameratype.c_str());
            retcd = 0;
        } else if (retcd < 0) {
            av_strerror(retcd, errstr, sizeof(errstr));
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:Rec frame error:%s")
                    ,cameratype.c_str(), errstr);
            retcd = -1;
        } else {
            retcd = -1;
        }
        av_frame_free(&hw_frame);
        return retcd;
    }
    frame->format=AV_PIX_FMT_NV12;

    retcd = av_hwframe_transfer_data(frame, hw_frame, 0);
    if (retcd < 0) {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Error transferring HW decoded to system memory")
            ,cameratype.c_str());
        av_frame_free(&hw_frame);
        return -1;
    }

    av_frame_free(&hw_frame);

    return 1;
}

int cls_netcam::decode_drm()
{
    int retcd;
    char errstr[128];
    AVFrame *hw_frame = nullptr;

    hw_frame = av_frame_alloc();

    retcd = avcodec_receive_frame(codec_context, hw_frame);
    if ((interrupted) || (handler_stop) || (retcd < 0) ){
        if (retcd == AVERROR(EAGAIN)){
            retcd = 0;
        } else if (retcd == AVERROR_INVALIDDATA) {
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:Ignoring packet with invalid data")
                ,cameratype.c_str());
            retcd = 0;
        } else if (retcd < 0) {
            av_strerror(retcd, errstr, sizeof(errstr));
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:Rec frame error:%s")
                    ,cameratype.c_str(), errstr);
            retcd = -1;
        } else {
            retcd = -1;
        }
        av_frame_free(&hw_frame);
        return retcd;
    }
    frame->format=AV_PIX_FMT_NV12;

    retcd = av_hwframe_transfer_data(frame, hw_frame, 0);
    if (retcd < 0) {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Error transferring HW decoded to system memory")
            ,cameratype.c_str());
        av_frame_free(&hw_frame);
        return -1;
    }

    av_frame_free(&hw_frame);

    return 1;
}

int cls_netcam::decode_video()
{
    int retcd;
    char errstr[128];

    /* The Invalid data problem comes frequently.  Usually at startup of rtsp cameras.
    * We now ignore those packets so this function would need to fail on a different error.
    * We should consider adding a maximum count of these errors and reset every time
    * we get a good image.
    */
    if (handler_stop) {
        return 0;
    }

    retcd = avcodec_send_packet(codec_context, packet_recv);
    if ((interrupted) || (handler_stop)) {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Interrupted or handler_stop on send")
            ,cameratype.c_str());
        return -1;
    }
    if (retcd == AVERROR_INVALIDDATA) {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Send ignoring packet with invalid data")
            ,cameratype.c_str());
        return 0;
    }
    if (retcd < 0 && retcd != AVERROR_EOF) {
        av_strerror(retcd, errstr, sizeof(errstr));
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Error sending packet to codec:%s")
            ,cameratype.c_str(), errstr);
        if (service == "file") {
            return 0;
        } else {
            return -1;
        }
    }

    if (hw_type == AV_HWDEVICE_TYPE_VAAPI) {
        retcd = decode_vaapi();
    } else if (hw_type == AV_HWDEVICE_TYPE_CUDA) {
        retcd = decode_cuda();
    } else if (hw_type == AV_HWDEVICE_TYPE_DRM) {
        retcd = decode_drm();
    } else {
        retcd = decode_sw();
    }

    return retcd;
}

int cls_netcam::decode_packet()
{
    int frame_size;
    int retcd;

    if (handler_stop) {
        return -1;
    }

    if (packet_recv->stream_index == audio_stream_index) {
        MOTION_LOG(ERR, NO_ERRNO
            ,_("%s:Error decoding video packet...it is audio")
            ,cameratype.c_str());
    }

    retcd = decode_video();
    if (retcd <= 0) {
        return retcd;
    }
    frame_size = av_image_get_buffer_size(
        (enum AVPixelFormat) frame->format
        , frame->width, frame->height, 1);

    check_buffsize(img_recv, (uint)frame_size);
    check_buffsize(img_latest, (uint)frame_size);

    retcd = av_image_copy_to_buffer(
        (uint8_t *)img_recv->ptr
        , frame_size
        , (const uint8_t * const*)frame
        , frame->linesize
        , (enum AVPixelFormat)frame->format
        , frame->width, frame->height, 1);
    if ((retcd < 0) || (interrupted)) {
        MOTION_LOG(ERR, NO_ERRNO
            ,_("%s:Error decoding video packet:Copying to buffer")
            ,cameratype.c_str());
        return -1;
    }

    img_recv->used = (uint)frame_size;

    return frame_size;
}

void cls_netcam::hwdecoders()
{
    AVBufferRef *hw_test_ctx = nullptr;
    int indx;

    /* High Res pass through does not decode images into frames*/
    if ((high_resolution && passthrough) || (first_image == false)) {
        return;
    }

    if (decoder_nm == "default") {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Testing for hardware decoders")
            , cameratype.c_str());
        /* Use VAAPI if available*/
        if (av_hwdevice_find_type_by_name("vaapi") == AV_HWDEVICE_TYPE_NONE) {
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:vaapi hardware decoding is not available")
                , cameratype.c_str());
        } else {
            if (av_hwdevice_ctx_create(&hw_device_ctx
                    , AV_HWDEVICE_TYPE_VAAPI, NULL, NULL, 0) == 0) {
                decoder_nm = "vaapi";
            } else {
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:vaapi hardware decoding is not available")
                    , cameratype.c_str());
            }
            if (hw_test_ctx   != nullptr) {
                av_buffer_unref(&hw_device_ctx);
                hw_test_ctx   = nullptr;
            }
        }
    }

    /* If still default, use CUDA if available*/
    if (decoder_nm == "default") {
        if (av_hwdevice_find_type_by_name("cuda") == AV_HWDEVICE_TYPE_NONE) {
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:cuda hardware decoding is not available")
                , cameratype.c_str());
        } else {
            if (av_hwdevice_ctx_create(&hw_device_ctx
                    , AV_HWDEVICE_TYPE_CUDA, NULL, NULL, 0) == 0) {
                decoder_nm = "cuda";
            } else {
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:cuda hardware decoding is not available")
                    , cameratype.c_str());
            }
            if (hw_test_ctx   != nullptr) {
                av_buffer_unref(&hw_device_ctx);
                hw_test_ctx   = nullptr;
            }
        }
    }

    /* If still default, use DRM if available*/
    if (decoder_nm == "default") {
        if (av_hwdevice_find_type_by_name("drm") == AV_HWDEVICE_TYPE_NONE) {
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:drm hardware decoding is not available")
                , cameratype.c_str());
        } else {
            if (av_hwdevice_ctx_create(&hw_device_ctx
                    , AV_HWDEVICE_TYPE_DRM, NULL, NULL, 0) == 0) {
                decoder_nm = "drm";
            } else {
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:drm hardware decoding is not available")
                    , cameratype.c_str());
            }
            if (hw_test_ctx   != nullptr) {
                av_buffer_unref(&hw_device_ctx);
                hw_test_ctx   = nullptr;
            }
        }
    }

    /* If still default, use Software*/
    if (decoder_nm == "default") {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:No hardware decoders available.  Using software decoding")
            , cameratype.c_str());
        decoder_nm = "sw";
    } else {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Using %s hardware decoder.")
            , cameratype.c_str(), decoder_nm.c_str());
    }

    /* Update parms_array*/
    for (indx=0;indx<params->params_cnt;indx++) {
        if (params->params_array[indx].param_name == "decoder") {
            params->params_array[indx].param_value = decoder_nm;
            break;
        }
    }
    return;
}

void cls_netcam::decoder_msg(int retcd, const char* fnc_nm)
{
    char errstr[128];
    int indx;

    if (interrupted) {
        MOTION_LOG(ERR, NO_ERRNO
            ,_("%s:Interrupted"),cameratype.c_str());
    } else {
        if (retcd < 0) {
            av_strerror(retcd, errstr, sizeof(errstr));
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:%s:%s"),cameratype.c_str()
                ,fnc_nm, errstr);
        } else {
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:%s:Failed"), cameratype.c_str()
                ,fnc_nm);
        }
    }

    if (decoder_nm != "sw") {
        MOTION_LOG(NTC, NO_ERRNO
            ,_("%s:Decoder %s did not work.")
            ,cameratype.c_str(), decoder_nm.c_str());
        MOTION_LOG(NTC, NO_ERRNO
            ,_("%s:Ignoring requested decoder %s")
            ,cameratype.c_str(), decoder_nm.c_str());

        for (indx=0;indx<params->params_cnt;indx++) {
            if (params->params_array[indx].param_name == "decoder") {
                params->params_array[indx].param_value = "sw";
                break;
            }
        }
        hw_type = AV_HWDEVICE_TYPE_NONE;
        decoder_nm = "sw";
    }
}

int cls_netcam::init_vaapi()
{
    int retcd, indx;
    AVPixelFormat *pixelformats = nullptr;

    MOTION_LOG(INF, NO_ERRNO
        ,_("%s:Initializing vaapi decoder")
        ,cameratype.c_str());

    hw_type = av_hwdevice_find_type_by_name("vaapi");
    if (hw_type == AV_HWDEVICE_TYPE_NONE) {
        MOTION_LOG(ERR, NO_ERRNO,_("%s:Unable to find vaapi hw device")
            , cameratype.c_str());
        decoder_msg(0, "av_hwdevice");
        return -1;
    }

    codec_context = avcodec_alloc_context3(decoder);
    if ((codec_context == nullptr) || (interrupted)) {
        decoder_msg(0, "avcodec_alloc_context3");
        return -1;
    }

    retcd = avcodec_parameters_to_context(codec_context,strm->codecpar);
    if ((retcd < 0) || (interrupted)) {
        decoder_msg(retcd, "avcodec_parameters_to_context");
        return -1;
    }

    hw_pix_fmt = AV_PIX_FMT_VAAPI;
    codec_context->get_format  = netcam_getfmt_vaapi;
    av_opt_set_int(codec_context, "refcounted_frames", 1, 0);
    codec_context->sw_pix_fmt = AV_PIX_FMT_YUV420P;
    codec_context->pix_fmt= AV_PIX_FMT_YUV420P;
    codec_context->hwaccel_flags=
        AV_HWACCEL_FLAG_ALLOW_PROFILE_MISMATCH |
        AV_HWACCEL_FLAG_IGNORE_LEVEL;

    retcd = av_hwdevice_ctx_create(&hw_device_ctx, hw_type, NULL, NULL, 0);
    if (retcd < 0) {
        decoder_msg(retcd, "hwctx");
        return -1;
    }

    codec_context->hw_device_ctx = av_buffer_ref(hw_device_ctx);

    AVBufferRef *hw_frames_ref = nullptr;
    AVHWFramesContext *frames_ctx = nullptr;

    hw_frames_ref = av_hwframe_ctx_alloc(
        codec_context->hw_device_ctx);
    if (hw_frames_ref == nullptr) {
        decoder_msg(retcd, "initvaapi 2");
        return -1;
    }

    frames_ctx = (AVHWFramesContext *)(hw_frames_ref->data);
    frames_ctx->format    = AV_PIX_FMT_VAAPI;
    frames_ctx->sw_format = AV_PIX_FMT_YUV420P;
    frames_ctx->width     = codec_context->width;
    frames_ctx->height    = codec_context->height;
    frames_ctx->initial_pool_size = 20;
    retcd = av_hwframe_ctx_init(hw_frames_ref);
    if (retcd < 0) {
        decoder_msg(retcd, "initvaapi 2");
        av_buffer_unref(&hw_frames_ref);
        return -1;
    }
    codec_context->hw_frames_ctx = av_buffer_ref(hw_frames_ref);
    if (codec_context->hw_frames_ctx == nullptr) {
        decoder_msg(retcd, "initvaapi 2");
        av_buffer_unref(&hw_frames_ref);
        return -1;
    }
    av_buffer_unref(&hw_frames_ref);

    retcd = av_hwframe_transfer_get_formats(
        codec_context->hw_frames_ctx
        , AV_HWFRAME_TRANSFER_DIRECTION_FROM
        , &pixelformats
        , 0);
    if (retcd < 0) {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Error enumerating HW pixel types")
            ,cameratype.c_str());
        decoder_msg(retcd, "initvaapi 3");
        return -1;
    }
    /* Note that while these are listed as available, there
        is currently no way to get them from HW decoder without
        triggering a segfault in vaapi driver.
    */
    const AVPixFmtDescriptor *descr;
    for (indx=0; pixelformats[indx] != AV_PIX_FMT_NONE; indx++) {
        descr = av_pix_fmt_desc_get(pixelformats[indx]);
        MOTION_LOG(DBG, NO_ERRNO
            , _("%s:Available HW pixel type:%s")
            , cameratype.c_str()
            ,descr->name);
    }
    av_freep(&pixelformats);

    return 0;
}

int cls_netcam::init_cuda()
{
    int retcd;

    MOTION_LOG(INF, NO_ERRNO
        ,_("%s:Initializing cuda decoder"),cameratype.c_str());

    hw_type = av_hwdevice_find_type_by_name("cuda");
    if (hw_type == AV_HWDEVICE_TYPE_NONE){
        MOTION_LOG(ERR, NO_ERRNO,_("%s:Unable to find cuda hw device")
            , cameratype.c_str());
        decoder_msg(0, "av_hwdevice");
        return -1;
    }

    codec_context = avcodec_alloc_context3(decoder);
    if ((codec_context == nullptr) || (interrupted)){
        decoder_msg(0, "avcodec_alloc_context3");
        return -1;
    }

    retcd = avcodec_parameters_to_context(codec_context,strm->codecpar);
    if ((retcd < 0) || (interrupted)) {
        decoder_msg(retcd, "avcodec_parameters_to_context");
        return -1;
    }

    hw_pix_fmt = AV_PIX_FMT_CUDA;
    codec_context->get_format  = netcam_getfmt_cuda;
    av_opt_set_int(codec_context, "refcounted_frames", 1, 0);
    codec_context->sw_pix_fmt = AV_PIX_FMT_YUV420P;
    codec_context->hwaccel_flags=
        AV_HWACCEL_FLAG_ALLOW_PROFILE_MISMATCH |
        AV_HWACCEL_FLAG_IGNORE_LEVEL;

    retcd = av_hwdevice_ctx_create(&hw_device_ctx, hw_type, NULL, NULL, 0);
    if (retcd < 0){
        decoder_msg(retcd, "hwctx");
        return -1;
    }
    codec_context->hw_device_ctx = av_buffer_ref(hw_device_ctx);

    return 0;
}

int cls_netcam::init_drm()
{
    int retcd;

    MOTION_LOG(INF, NO_ERRNO
        ,_("%s:Initializing drm decoder")
        ,cameratype.c_str());

    hw_type = av_hwdevice_find_type_by_name("drm");
    if (hw_type == AV_HWDEVICE_TYPE_NONE){
        MOTION_LOG(ERR, NO_ERRNO,_("%s:Unable to find drm hw device")
            , cameratype.c_str());
        decoder_msg(0, "av_hwdevice");
        return -1;
    }

    codec_context = avcodec_alloc_context3(decoder);
    if ((codec_context == nullptr) || (interrupted)){
        decoder_msg(0, "avcodec_alloc_context3");
        return -1;
    }

    retcd = avcodec_parameters_to_context(codec_context,strm->codecpar);
    if ((retcd < 0) || (interrupted)) {
        decoder_msg(retcd, "avcodec_parameters_to_context");
        return -1;
    }

    hw_pix_fmt = AV_PIX_FMT_DRM_PRIME;
    codec_context->get_format  = netcam_getfmt_drm;
    av_opt_set_int(codec_context, "refcounted_frames", 1, 0);
    codec_context->sw_pix_fmt = AV_PIX_FMT_YUV420P;
    codec_context->hwaccel_flags=
        AV_HWACCEL_FLAG_ALLOW_PROFILE_MISMATCH |
        AV_HWACCEL_FLAG_IGNORE_LEVEL;

    retcd = av_hwdevice_ctx_create(&hw_device_ctx, hw_type, NULL, NULL, 0);
    if (retcd < 0){
        decoder_msg(retcd, "hwctx");
        return -1;
    }
    codec_context->hw_device_ctx = av_buffer_ref(hw_device_ctx);

    return 0;
}

int cls_netcam::init_swdecoder()
{
    int retcd;

    if (decoder_nm != "sw") {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Initializing decoder %s")
            ,cameratype.c_str(),decoder_nm.c_str());

        decoder = avcodec_find_decoder_by_name(decoder_nm.c_str());
        if (decoder == nullptr) {
            decoder_msg(0, "avcodec_find_decoder_by_name");
            decoder_nm = "sw";
        } else {
            MOTION_LOG(NTC, NO_ERRNO
                ,_("%s:Using decoder %s")
                , cameratype.c_str()
                , decoder_nm.c_str());
        }
    }
    if (decoder == nullptr) {
        decoder = avcodec_find_decoder(strm->codecpar->codec_id);
    }
    if ((decoder == nullptr) || (interrupted)) {
        decoder_msg(0, "avcodec_find_decoder");
        return -1;
    }
    MOTION_LOG(INF, NO_ERRNO
        ,_("%s:Initializing decoder for %s")
        ,cameratype.c_str()
        ,avcodec_get_name(strm->codecpar->codec_id));

    codec_context = avcodec_alloc_context3(decoder);
    if ((codec_context == nullptr) || (interrupted)) {
        decoder_msg(0, "avcodec_alloc_context3");
        return -1;
    }

    retcd = avcodec_parameters_to_context(codec_context, strm->codecpar);
    if ((retcd < 0) || (interrupted)) {
        decoder_msg(retcd, "avcodec_parameters_to_context");
        return -1;
    }

    codec_context->error_concealment = FF_EC_GUESS_MVS | FF_EC_DEBLOCK;
    codec_context->err_recognition = AV_EF_IGNORE_ERR;

    return 0;
}

int cls_netcam::open_codec()
{
    int retcd;

    if (handler_stop) {
        return -1;
    }

    hwdecoders();

    retcd = av_find_best_stream(format_context
                , AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if ((retcd < 0) || (interrupted)) {
        audio_stream_index = -1;
    } else {
        audio_stream_index = retcd;
    }

    decoder = nullptr;
    retcd = av_find_best_stream(format_context
                , AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if ((retcd < 0) || (interrupted)) {
        decoder_msg(retcd, "av_find_best_stream");
        return -1;
    }
    video_stream_index = retcd;
    strm = format_context->streams[video_stream_index];

    if (decoder_nm == "vaapi") {
        if (init_vaapi() < 0) {
            init_swdecoder();
        }
    } else if (decoder_nm == "cuda"){
        if (init_cuda() < 0 ) {
            init_swdecoder();
        }
    } else if (decoder_nm == "drm"){
        if (init_drm() < 0) {;
            init_swdecoder();
        }
    } else {
        init_swdecoder();
    }

    retcd = avcodec_open2(codec_context, decoder, nullptr);
    if ((retcd < 0) || (interrupted)) {
        decoder_msg(retcd, "avcodec_open2");
        return -1;
    }

    MOTION_LOG(INF, NO_ERRNO
        ,_("%s:Decoder opened"),cameratype.c_str());

    return 0;
}

int cls_netcam::open_sws()
{
    if (handler_stop) {
        return -1;
    }

    swsframe_in = av_frame_alloc();
    if (swsframe_in == nullptr) {
        if (status == NETCAM_NOTCONNECTED) {
            MOTION_LOG(ERR, NO_ERRNO
                , _("%s:Unable to allocate swsframe_in.")
                , cameratype.c_str());
        }
        context_close();
        return -1;
    }

    swsframe_out = av_frame_alloc();
    if (swsframe_out == nullptr) {
        if (status == NETCAM_NOTCONNECTED) {
            MOTION_LOG(ERR, NO_ERRNO
                , _("%s:Unable to allocate swsframe_out.")
                , cameratype.c_str());
        }
        context_close();
        return -1;
    }

    /*
     *  The scaling context is used to change dimensions to config file and
     *  also if the format sent by the camera is not YUV420.
     */
    if (check_pixfmt() != 0) {
        const AVPixFmtDescriptor *descr;
        descr = av_pix_fmt_desc_get((AVPixelFormat)frame->format);
        MOTION_LOG(INF, NO_ERRNO
            , _("%s:Pixel format %s will be converted.")
            , cameratype.c_str(), descr->name);
    }

    swsctx = sws_getContext(
         frame->width
        ,frame->height
        ,(enum AVPixelFormat)frame->format
        ,imgsize.width
        ,imgsize.height
        ,AV_PIX_FMT_YUV420P
        ,SWS_BICUBIC,nullptr,nullptr,nullptr);
    if (swsctx == nullptr) {
        if (status == NETCAM_NOTCONNECTED) {
            MOTION_LOG(ERR, NO_ERRNO
                , _("%s:Unable to allocate scaling context.")
                , cameratype.c_str());
        }
        context_close();
        return -1;
    }

    swsframe_size = av_image_get_buffer_size(
        AV_PIX_FMT_YUV420P, imgsize.width, imgsize.height, 1);
    if (swsframe_size <= 0) {
        if (status == NETCAM_NOTCONNECTED) {
            MOTION_LOG(ERR, NO_ERRNO
                , _("%s:Error determining size of frame out")
                , cameratype.c_str());
        }
        context_close();
        return -1;
    }

    /* the image buffers must be big enough to hold the final frame after resizing */
    check_buffsize(img_recv, (uint)swsframe_size);
    check_buffsize(img_latest, (uint)swsframe_size);

    return 0;
}

int cls_netcam::resize()
{
    int      retcd;
    char     errstr[128];
    uint8_t *buffer_out;

    if (handler_stop) {
        return -1;
    }

    if (swsctx == nullptr) {
        if (open_sws() < 0) {
            return -1;
        }
    }
    retcd = av_image_fill_arrays(
        swsframe_in->data
        , swsframe_in->linesize
        , (uint8_t*)img_recv->ptr
        , (enum AVPixelFormat)frame->format
        , frame->width, frame->height, 1);
    if (retcd < 0) {
        if (status == NETCAM_NOTCONNECTED) {
            av_strerror(retcd, errstr, sizeof(errstr));
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:Error allocating picture in:%s")
                , cameratype.c_str(), errstr);
        }
        context_close();
        return -1;
    }

    buffer_out=(uint8_t *)av_malloc((uint)swsframe_size*sizeof(uint8_t));

    retcd = av_image_fill_arrays(
        swsframe_out->data
        , swsframe_out->linesize
        , buffer_out, AV_PIX_FMT_YUV420P
        , imgsize.width, imgsize.height, 1);
    if (retcd < 0) {
        if (status == NETCAM_NOTCONNECTED) {
            av_strerror(retcd, errstr, sizeof(errstr));
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:Error allocating picture out:%s")
                , cameratype.c_str(), errstr);
        }
        context_close();
        return -1;
    }

    retcd = sws_scale(
        swsctx
        ,(const uint8_t* const *)swsframe_in->data
        ,swsframe_in->linesize
        ,0
        ,frame->height
        ,swsframe_out->data
        ,swsframe_out->linesize);
    if (retcd < 0) {
        if (status == NETCAM_NOTCONNECTED) {
            av_strerror(retcd, errstr, sizeof(errstr));
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:Error resizing/reformatting:%s")
                , cameratype.c_str(), errstr);
        }
        context_close();
        return -1;
    }

    retcd = av_image_copy_to_buffer(
        (uint8_t *)img_recv->ptr
        , swsframe_size
        , (const uint8_t * const*)swsframe_out
        , swsframe_out->linesize
        , AV_PIX_FMT_YUV420P
        , imgsize.width, imgsize.height, 1);
    if (retcd < 0) {
        if (status == NETCAM_NOTCONNECTED) {
            av_strerror(retcd, errstr, sizeof(errstr));
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:Error putting frame into output buffer:%s")
                , cameratype.c_str(), errstr);
        }
        context_close();
        return -1;
    }
    img_recv->used = (uint)swsframe_size;

    av_free(buffer_out);

    return 0;
}

void cls_netcam::pkt_ts()
{
    int64_t usec_ltncy;
    AVRational tbase;
    struct timespec tmp_tm;

    if (connection_pts == -1) {
        if (packet_recv->pts == AV_NOPTS_VALUE) {
            connection_pts = 0;
        } else {
            connection_pts = packet_recv->pts;
        }
        clock_gettime(CLOCK_MONOTONIC, &connection_tm);
    }

    if (packet_recv->pts == AV_NOPTS_VALUE) {
        clock_gettime(CLOCK_MONOTONIC, &tmp_tm);

        tbase = format_context->streams[packet_recv->stream_index]->time_base;
        if (tbase.num == 0) {
            tbase.num = 1;
        }
        usec_ltncy = (((tmp_tm.tv_sec - connection_tm.tv_sec) * 1000000) +
                ((tmp_tm.tv_nsec - connection_tm.tv_nsec) / 1000));
        if (usec_ltncy < 0) {
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:Latency calculation error ")
                , cameratype.c_str());
            usec_ltncy = 0;
        }

        packet_recv->pts = connection_pts
            + av_rescale(usec_ltncy, tbase.den/tbase.num, 1000000);

    }

    if (packet_recv->dts == AV_NOPTS_VALUE) {
        packet_recv->dts = packet_recv->pts;
    }

    last_pts = packet_recv->pts;

}

int cls_netcam::read_image()
{
    int  size_decoded, retcd, errcnt, nodata;
    bool haveimage;
    char errstr[128];
    netcam_buff *xchg;

    if (handler_stop) {
        return -1;
    }

    packet_recv = mypacket_alloc(packet_recv);

    interrupted=false;
    idur = cfg_idur;

    status = NETCAM_READINGIMAGE;
    img_recv->used = 0;
    size_decoded = 0;
    errcnt = 0;
    haveimage = false;
    nodata = 0;

    while ((!haveimage) && (!interrupted)) {
        clock_gettime(CLOCK_MONOTONIC, &ist_tm);
        retcd = av_read_frame(format_context, packet_recv);
        if (retcd < 0 ) {
            errcnt++;
        }
        if ((interrupted) || (errcnt > 1)) {
            if (interrupted) {
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:Interrupted")
                    ,cameratype.c_str());
            } else {
                av_strerror(retcd, errstr, sizeof(errstr));
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:av_read_frame:%s" )
                    ,cameratype.c_str(),errstr);
            }
            free_pkt();
            context_close();
            return -1;
        } else {
            errcnt = 0;
            if ((packet_recv->stream_index == video_stream_index) ||
                (packet_recv->stream_index == audio_stream_index)) {
                /* For a high resolution pass-through we don't decode the image */
                if ((high_resolution && passthrough) ||
                    (packet_recv->stream_index != video_stream_index)) {
                    if (packet_recv->data != nullptr) {
                        size_decoded = 1;
                    }
                } else {
                    size_decoded = decode_packet();
                }
            }
            if (size_decoded > 0) {
                haveimage = true;
            } else if (size_decoded == 0) {
                /* Did not fail, just didn't get anything.  Try again */
                free_pkt();
                packet_recv = mypacket_alloc(packet_recv);

                /* The 1000 is arbitrary */
                nodata++;
                if (nodata > 1000) {
                    context_close();
                    return -1;
                }

            } else {
                free_pkt();
                context_close();
                return -1;
            }
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &ist_tm);
    clock_gettime(CLOCK_MONOTONIC, &img_recv->image_time);
    last_stream_index = packet_recv->stream_index;

    pkt_ts();

    if (!first_image) {
        status = NETCAM_CONNECTED;
    }

    /* Skip resize/pix format for high pass-through */
    if (!(high_resolution && passthrough) &&
        (packet_recv->stream_index == video_stream_index)) {

        if ((imgsize.width  != frame->width) ||
            (imgsize.height != frame->height) ||
            (check_pixfmt() != 0)) {
            if (resize() < 0) {
                free_pkt();
                context_close();
                return -1;
            }
        }
    }

    pthread_mutex_lock(&mutex);
        idnbr++;
        if (passthrough) {
            pktarray_add();
        }
        if (!(high_resolution && passthrough) &&
            (packet_recv->stream_index == video_stream_index)) {
            xchg = img_latest;
            img_latest = img_recv;
            img_recv = xchg;
        }
    pthread_mutex_unlock(&mutex);

    clock_gettime(CLOCK_MONOTONIC, &ist_tm);
    free_pkt();

    if (format_context->streams[video_stream_index]->avg_frame_rate.den > 0) {
        src_fps = (int)(
            (format_context->streams[video_stream_index]->avg_frame_rate.num /
            format_context->streams[video_stream_index]->avg_frame_rate.den) +
            0.5);
        if (capture_rate < 1) {
            capture_rate = src_fps + 1;
            if (pts_adj == false) {
                MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:capture_rate not specified in params. Using %d")
                    ,cameratype.c_str(),capture_rate);
            }
        }
    } else {
        if (capture_rate < 1) {
            capture_rate = cfg_framerate;
            if (pts_adj == false) {
               MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:capture_rate not specified.")
                    ,cameratype.c_str());
               MOTION_LOG(INF, NO_ERRNO
                    ,_("%s:Using framerate %d")
                    ,cameratype.c_str(), capture_rate);
            }
        }
    }

    return 0;
}

int cls_netcam::ntc()
{
    if ((handler_stop) || (!first_image)) {
        return 0;
    }

    /* High Res pass through does not decode images into frames*/
    if (high_resolution && passthrough) {
        return 0;
    }

    if ((imgsize.width == 0) || (imgsize.height == 0) ||
        (frame->width == 0) || (frame->height == 0)){
            return 0;
    }

    if ((imgsize.width  != frame->width) ||
        (imgsize.height != frame->height)) {
        MOTION_LOG(NTC, NO_ERRNO, "");
        MOTION_LOG(NTC, NO_ERRNO, "******************************************************");
        MOTION_LOG(NTC, NO_ERRNO, _("The network camera is sending pictures at %dx%d")
            , frame->width,frame->height);
        MOTION_LOG(NTC, NO_ERRNO, _("resolution but config is %dx%d. If possible change")
            , imgsize.width,imgsize.height);
        MOTION_LOG(NTC, NO_ERRNO, _("the netcam or config so that the image height and"));
        MOTION_LOG(NTC, NO_ERRNO, _("width are the same to lower the CPU usage."));
        MOTION_LOG(NTC, NO_ERRNO, "******************************************************");
        MOTION_LOG(NTC, NO_ERRNO, "");
    }

    return 0;
}

void cls_netcam::set_options()
{
    std::string tmp;
    int indx, indx2;
    ctx_params_item *itm;
    bool chgnew;

    if ((service == "rtsp") ||
        (service == "rtsps") ||
        (service == "rtmp")) {
        util_parms_add_default(params,
            {"dict_rtsp_transport","tcp",PARM_SRC_SYS, PARM_TYP_LIST
            , PARM_LVL_01, PARM_CHG_CODE,{"tcp","udp"},""});

    } else if ((service == "http") ||
               (service == "https")) {
        util_parms_add_default(params,
            {"input_format","mjpeg",PARM_SRC_SYS, PARM_TYP_STRING
            , PARM_LVL_01, PARM_CHG_CODE,{""},""});
        util_parms_add_default(params,
            {"dict_reconnect_on_network_error","1",PARM_SRC_SYS, PARM_TYP_INT
            , PARM_LVL_01, PARM_CHG_CODE,{""},""});
        util_parms_add_default(params,
            {"dict_reconnect_at_eof","1",PARM_SRC_SYS, PARM_TYP_INT
            , PARM_LVL_01, PARM_CHG_CODE,{""},""});
        util_parms_add_default(params,
            {"dict_reconnect","1",PARM_SRC_SYS, PARM_TYP_INT
            , PARM_LVL_01, PARM_CHG_CODE,{""},""});
        util_parms_add_default(params,
            {"dict_multiple_requests","1",PARM_SRC_SYS, PARM_TYP_INT
            , PARM_LVL_01, PARM_CHG_CODE,{""},""});
        util_parms_add_default(params,
            {"dict_reconnect_streamed","1",PARM_SRC_SYS, PARM_TYP_INT
            , PARM_LVL_01, PARM_CHG_CODE,{""},""});

    } else if (service == "v4l2") {
        util_parms_add_default(params,
            {"input_format","video4linux2",PARM_SRC_SYS, PARM_TYP_STRING
            , PARM_LVL_01, PARM_CHG_CODE,{""},""});

        tmp = std::to_string(cfg_framerate);
        util_parms_add_default(params,
            {"dict_framerate", tmp,PARM_SRC_SYS, PARM_TYP_INT
            , PARM_LVL_01, PARM_CHG_CODE,{""},""});

        tmp = std::to_string(cfg_width) + "x" + std::to_string(cfg_height);
        util_parms_add_default(params,
            {"dict_video_size", tmp, PARM_SRC_SYS, PARM_TYP_STRING
            , PARM_LVL_01, PARM_CHG_CODE,{""},""});

    }

    for (indx=0;indx<params->params_cnt;indx++) {
        itm = &params->params_array[indx];
        if (itm->param_name.substr(0,5) == "dict_") {
            av_dict_set(&opts
                ,itm->param_name.substr(5).c_str()
                ,itm->param_value.c_str(), 0);
            MOTION_LOG(DBG, NO_ERRNO
                ,_("av_dict_set %s = %s")
                , itm->param_name.substr(5).c_str()
                , itm->param_value.c_str());
        } else if ((itm->param_name == "input_format") &&
            (itm->param_value != "")) {
            format_context->iformat = av_find_input_format(itm->param_value.c_str());
            if (status == NETCAM_NOTCONNECTED) {
                MOTION_LOG(INF, NO_ERRNO,_("%s:%s = %s")
                    ,cameratype.c_str()
                    ,itm->param_name.c_str(),itm->param_value.c_str());
            }

        }
    }

    /*copy from params back into src since params may have newly changed/added items*/
    for (indx=0;indx<params->params_cnt;indx++) {
        chgnew = true;
        for (indx2=0;indx2<prm_s->params_cnt;indx2++) {
            if ((prm_s->params_array[indx2].param_name == params->params_array[indx].param_name) &&
                (prm_s->params_array[indx2].param_value == params->params_array[indx].param_value)) {
                chgnew = false;
            }
        }
        if (chgnew == true) {
            util_parms_add(prm_s,params->params_array[indx]);
        }
    }

}

void cls_netcam::set_path ()
{
    ctx_url url;

    path = "";

    if (high_resolution) {
        url_parse(&url, cam->cfg->netcam_high_url);
    } else {
        url_parse(&url, cam->cfg->netcam_url);
    }

    if (cam->cfg->netcam_userpass != "") {
        url.userpass = cam->cfg->netcam_userpass;
    }

    if  (url.service == "v4l2") {
        path = url.path;
        MOTION_LOG(INF, NO_ERRNO
            ,_("Setting up v4l2"));
    } else if (url.service == "file") {
        filedir = url.path;
        filelist_load();
        MOTION_LOG(INF, NO_ERRNO
            ,_("Setting up file"));
    } else {
        MOTION_LOG(INF, NO_ERRNO
            ,_("Setting up %s "),url.service.c_str());
        if (url.userpass.length() > 0) {
            path = url.service + "://" +
                url.userpass + "@" + url.host +":"+
                std::to_string(url.port) + url.path;
        } else {
            path = url.service + "://" +
                url.host + ":" + std::to_string(url.port) + url.path;
        }
    }

    service = url.service;
}

void cls_netcam::set_parms ()
{
    int indx;

    context_null();
    threadnbr = cam->cfg->device_id;
    cfg_width = cam->cfg->width;
    cfg_height = cam->cfg->height;
    cfg_framerate = cam->cfg->framerate;

    if (high_resolution) {
        cam->imgs.width_high  = 0;
        cam->imgs.height_high = 0;
        cam->imgs.size_high   = 0;
        imgsize.width = 0;
        imgsize.height = 0;
        cameratype = _("High");
        params = cam->cfg->params[cam->cfg->pmap[PARM_PCAT_NETH]];
        prm_s = cam->conf_src->params[cam->conf_src->pmap[PARM_PCAT_NETH]];
    } else {
        cam->imgs.width = cfg_width;
        cam->imgs.height = cfg_height;
        cam->imgs.size_norm = (cfg_width * cfg_height * 3) / 2;
        cam->imgs.motionsize = cfg_width * cfg_height;
        imgsize.width = cfg_width;
        imgsize.height = cfg_height;
        cameratype = _("Norm");
        params = cam->cfg->params[cam->cfg->pmap[PARM_PCAT_NET]];
        prm_s = cam->conf_src->params[cam->conf_src->pmap[PARM_PCAT_NET]];
    }
    camera_name = cam->cfg->device_name;

    MOTION_LOG(INF, NO_ERRNO
        , _("%s:Setting up camera(%s).")
        , cameratype.c_str(), camera_name.c_str());

    status = NETCAM_NOTCONNECTED;
    util_parms_add_default(params,
        {"decoder","default",PARM_SRC_SYS, PARM_TYP_STRING
        , PARM_LVL_01, PARM_CHG_CODE,{""},""});

    img_recv =(netcam_buff_ptr) mymalloc(sizeof(netcam_buff));
    img_recv->ptr =(char*) mymalloc(NETCAM_BUFFSIZE);
    img_latest =(netcam_buff_ptr) mymalloc(sizeof(netcam_buff));
    img_latest->ptr =(char*) mymalloc(NETCAM_BUFFSIZE);
    pktarray_size = 0;
    pktarray_index = -1;
    pktarray = nullptr;
    packet_recv = nullptr;
    first_image = true;
    src_fps =  -1; /* Default to neg so we know it has not been set */
    pts_adj = false;
    capture_rate = -1;
    video_stream_index = -1;
    audio_stream_index = -1;
    last_stream_index = -1;
    strm = nullptr;
    opts = nullptr;
    decoder = nullptr;
    idnbr = 0;
    swsframe_size = 0;
    hw_type = AV_HWDEVICE_TYPE_NONE;
    hw_pix_fmt = AV_PIX_FMT_NONE;
    connection_pts = -1;
    last_pts = 0;
    filenbr = 0;
    filelist.clear();
    filedir = "";
    cfg_idur = 3;
    scale = true;

    for (indx=0;indx<params->params_cnt;indx++) {
        if (params->params_array[indx].param_name == "decoder") {
            decoder_nm = params->params_array[indx].param_value;
            mylower(decoder_nm);
            if (decoder_nm == "") {
                decoder_nm = "default";
            }
        }
        if (params->params_array[indx].param_name == "capture_rate") {
            if (params->params_array[indx].param_value == "pts") {
                pts_adj = true;
            } else {
                capture_rate = mtoi(params->params_array[indx].param_value);
            }
        }
        if (params->params_array[indx].param_name == "interrupt") {
            cfg_idur = mtoi(params->params_array[indx].param_value);
        }
        if (params->params_array[indx].param_name == "scale") {
            scale = mtob(params->params_array[indx].param_value);
        }

    }
    if (cfg_idur < 1) {
        MOTION_LOG(ERR, NO_ERRNO, _("Invalid interrupt %d"),cfg_idur);
        cfg_idur = 3;
    }
    /* If this is the norm and we have a highres, then disable passthru on the norm */
    if ((high_resolution == false) &&
        (cam->cfg->netcam_high_url != "")) {
        passthrough = false;
    } else {
        passthrough = cam->movie_passthrough;
    }

    threadname = _("Unknown");

    clock_gettime(CLOCK_MONOTONIC, &frame_curr_tm);
    clock_gettime(CLOCK_MONOTONIC, &frame_prev_tm);
    clock_gettime(CLOCK_MONOTONIC, &connection_tm);
    clock_gettime(CLOCK_MONOTONIC, &ist_tm);
    clock_gettime(CLOCK_MONOTONIC, &icur_tm);

    interrupted = false;

    set_path();
}

/* Make a static copy of the stream information for use in passthrough processing */
int cls_netcam::copy_stream()
{
    AVStream  *transfer_stream, *stream_in;
    int        retcd, indx;

    pthread_mutex_lock(&mutex_transfer);
        if (transfer_format != nullptr) {
            avformat_close_input(&transfer_format);
        }
        transfer_format = avformat_alloc_context();
        for (indx = 0; indx < (int)format_context->nb_streams; indx++) {
            if ((audio_stream_index == indx) ||
                (video_stream_index == indx)) {
                transfer_stream = avformat_new_stream(transfer_format, nullptr);
                stream_in = format_context->streams[indx];
                retcd = avcodec_parameters_copy(transfer_stream->codecpar, stream_in->codecpar);
                if (retcd < 0) {
                    MOTION_LOG(ERR, NO_ERRNO
                        ,_("%s:Unable to copy codec parameters")
                        , cameratype.c_str());
                    pthread_mutex_unlock(&mutex_transfer);
                    return -1;
                }
                transfer_stream->time_base = stream_in->time_base;
                transfer_stream->avg_frame_rate = stream_in->avg_frame_rate;
            }
        }
    pthread_mutex_unlock(&mutex_transfer);

    MOTION_LOG(INF, NO_ERRNO, _("Stream copied for pass-through"));
    return 0;
}

int cls_netcam::open_context()
{
    int  retcd, wd, ht;
    char errstr[128];

    if (handler_stop) {
        return -1;
    }

    if (path == "") {
        if (status == NETCAM_NOTCONNECTED) {
            MOTION_LOG(ERR, NO_ERRNO, _("No path passed to connect"));
        }
        return -1;
    }

    opts = nullptr;
    format_context = avformat_alloc_context();
    format_context->interrupt_callback.callback = netcam_interrupt;
    format_context->interrupt_callback.opaque = this;
    interrupted = false;

    set_options();

    clock_gettime(CLOCK_MONOTONIC, &ist_tm);

    idur = cfg_idur * 3; /*3 is arbritrary multiplier to give connect more time than other steps*/

    MOTION_LOG(DBG, NO_ERRNO
        , _("%s:Opening camera"), cameratype.c_str());
    retcd = avformat_open_input(&format_context
        , path.c_str(), nullptr, &opts);
    if ((retcd < 0) || (interrupted) || (handler_stop) ) {
        if (status == NETCAM_NOTCONNECTED) {
            if (retcd < 0) {
                av_strerror(retcd, errstr, sizeof(errstr));
                MOTION_LOG(NTC, NO_ERRNO
                    ,_("%s:Unable to open camera(%s):%s")
                    , cameratype.c_str()
                    , camera_name.c_str(), errstr);
            } else if (interrupted) {
                MOTION_LOG(NTC, NO_ERRNO
                    ,_("%s:Unable to open camera(%s):timeout")
                    , cameratype.c_str()
                    , camera_name.c_str());
            }
        }
        av_dict_free(&opts);
        context_close();
        return -1;
    }
    clock_gettime(CLOCK_MONOTONIC, &ist_tm);
    av_dict_free(&opts);
    MOTION_LOG(INF, NO_ERRNO
        ,_("%s:Opened camera(%s)"), cameratype.c_str()
        , camera_name.c_str());


    /* fill out stream information */
    retcd = avformat_find_stream_info(format_context, nullptr);
    if ((retcd < 0) || (interrupted) || (handler_stop) ) {
        if (status == NETCAM_NOTCONNECTED) {
            if (retcd < 0) {
                av_strerror(retcd, errstr, sizeof(errstr));
                MOTION_LOG(ERR, NO_ERRNO
                    ,_("%s:Unable to find stream info:%s")
                    ,cameratype.c_str(), errstr);
            } else if (interrupted) {
                MOTION_LOG(ERR, NO_ERRNO
                    ,_("%s:Unable to find stream info")
                    ,cameratype.c_str());
            }
        }
        context_close();
        return -1;
    }

    clock_gettime(CLOCK_MONOTONIC, &ist_tm);
    /* there is no way to set the avcodec thread names, but they inherit
     * our thread name - so temporarily change our thread name to the
     * desired name */

    mythreadname_get(threadname);
    mythreadname_set("av", threadnbr, camera_name.c_str());
        retcd = open_codec();
    mythreadname_set(nullptr, 0, threadname.c_str());
    if ((retcd < 0) || (interrupted) || (handler_stop) ) {
        if (status == NETCAM_NOTCONNECTED) {
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:Unable to open codec context")
                ,cameratype.c_str());
        } else {
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:Connected and unable to open codec context")
                ,cameratype.c_str());
        }
        context_close();
        return -1;
    }

    if (codec_context->width <= 0 ||
        codec_context->height <= 0) {
        MOTION_LOG(ERR, NO_ERRNO
            ,_("%s:Camera image size is invalid")
            ,cameratype.c_str());
        context_close();
        return -1;
    }

    if (high_resolution) {
        if ((first_image == false) &&
            ((imgsize.width  != codec_context->width) ||
             (imgsize.height != codec_context->height))) {
            /*Camera dimensions changed on reconnect.  The camera thread
              sized every buffer (image ring, alg, draw) for the previous
              dimensions.  Signal the camera to re-init, matching the
              sibling guard in cls_camera::cam_next and the restart that
              release-4.7.1 performed when camera dimensions changed.*/
            cam->device_status = STATUS_CLOSED;
            cam->restart = true;
        }
        imgsize.width = codec_context->width;
        imgsize.height = codec_context->height;
        cam->imgs.width_high = imgsize.width;
        cam->imgs.height_high = imgsize.height;
    } else if (scale == false) {
        wd = codec_context->width;
        ht = codec_context->height;
        if (wd % 8) {
            wd = (wd - (wd % 8) + 8);
        }
        if (ht % 8) {
            ht = (ht - (ht % 8) + 8);
        }
        if ((wd != codec_context->width) ||
            (ht != codec_context->height)){
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s: Camera image %dx%d not modulo 8.  Scaling required %dx%d")
                , cameratype.c_str()
                , codec_context->width, codec_context->height
                , wd, ht);
        }
        if ((wd != cfg_width) || (ht != cfg_height)){
            cfg_width = wd;
            cfg_height = ht;
            cam->imgs.width = wd;
            cam->imgs.height = ht;
            cam->imgs.size_norm = ((wd * ht * 3) / 2);
            cam->imgs.motionsize = (wd * ht);
            imgsize.width = wd;
            imgsize.height = ht;
            /*Camera dimensions changed on reconnect.  The camera thread
              sized every buffer (image ring, alg, draw) for the previous
              dimensions.  Signal the camera to re-init, matching the
              sibling guard in cls_camera::cam_next and the restart that
              release-4.7.1 performed when camera dimensions changed.*/
            if (first_image == false) {
                cam->device_status = STATUS_CLOSED;
                cam->restart = true;
            }
        }
    }

    clock_gettime(CLOCK_MONOTONIC, &ist_tm);
    frame = av_frame_alloc();
    if (frame == nullptr) {
        if (status == NETCAM_NOTCONNECTED) {
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:Unable to allocate frame.")
                ,cameratype.c_str());
        }
        context_close();
        return -1;
    }

    if (passthrough) {
        retcd = copy_stream();
        if ((retcd < 0) || (interrupted)) {
            if (status == NETCAM_NOTCONNECTED) {
                MOTION_LOG(ERR, NO_ERRNO
                    ,_("%s:Failed to copy stream for pass-through.")
                    ,cameratype.c_str());
            }
            passthrough = false;
        }
    }
    if (high_resolution && (passthrough == false)) {
        cam->imgs.size_high = ((imgsize.width * imgsize.height * 3) / 2);
    }

    clock_gettime(CLOCK_MONOTONIC, &ist_tm);
    /* Validate that the previous steps opened the camera */
    retcd = read_image();
    if ((retcd < 0) || (interrupted)) {
        if (status == NETCAM_NOTCONNECTED) {
            MOTION_LOG(ERR, NO_ERRNO
                ,_("%s:Failed to read first image")
                ,cameratype.c_str());
        }
        context_close();
        return -1;
    }

    return 0;
}

int cls_netcam::connect()
{

    if (open_context() < 0) {
        return -1;
    }

    if (ntc() < 0 ) {
        return -1;
    }

    if (read_image() < 0) {
        return -1;
    }

    /* We use the status for determining whether to grab a image from
     * the Motion loop(see "next" function).  When we are initially starting,
     * we open and close the context and during this process we do not want the
     * Motion loop to start quite yet on this first image so we do
     * not set the status to connected
     */
    if (!first_image) {
        status = NETCAM_CONNECTED;

        MOTION_LOG(NTC, NO_ERRNO
            ,_("%s:Camera (%s) connected")
            , cameratype.c_str(),camera_name.c_str());

        MOTION_LOG(NTC, NO_ERRNO
            , _("%s:Netcam capture FPS is %d.")
            , cameratype.c_str(), capture_rate);

        if (src_fps > 0) {
            MOTION_LOG(NTC, NO_ERRNO
                , _("%s:Camera source is %d FPS")
                , cameratype.c_str(), src_fps);
        } else {
            MOTION_LOG(NTC, NO_ERRNO
                , _("%s:Unable to determine the camera source FPS.")
                , cameratype.c_str());
        }

        if (capture_rate < src_fps) {
            MOTION_LOG(NTC, NO_ERRNO
                , _("%s:Capture FPS less than camera FPS. Decoding errors will occur.")
                , cameratype.c_str());
            MOTION_LOG(NTC, NO_ERRNO
                , _("%s:Capture FPS should be greater than camera FPS.")
                , cameratype.c_str());
        }

        if (audio_stream_index != -1) {
            /* The following is not technically precise but we want to convey in simple terms
            * that the capture rate must go faster to account for the additional packets read
            * for the audio stream.  The technically correct process is that our wait timer in
            * the handler is only triggered when the last packet is a video stream
            */
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:An audio stream was detected.  Capture_rate increased to compensate.")
                ,cameratype.c_str());
        }
    }

    return 0;
}

void cls_netcam::handler_wait()
{
    int64_t usec_ltncy;
    AVRational tbase;
    struct timespec tmp_tm;

    clock_gettime(CLOCK_MONOTONIC, &tmp_tm);

    if (capture_rate < 1) {
        capture_rate = 1;
    }
    tbase = format_context->streams[video_stream_index]->time_base;
    if (tbase.num == 0) {
        tbase.num = 1;
    }

    /* FPS calculation from last frame capture */
    frame_curr_tm = tmp_tm;
    usec_ltncy = (1000000 / capture_rate) -
        ((frame_curr_tm.tv_sec - frame_prev_tm.tv_sec) * 1000000) -
        ((frame_curr_tm.tv_nsec - frame_prev_tm.tv_nsec)/1000);

    /* Adjust to clock and pts timer */
    if (pts_adj == true) {
        usec_ltncy +=
            + (av_rescale(last_pts, 1000000, tbase.den/tbase.num)
            - av_rescale(connection_pts, 1000000, tbase.den/tbase.num))
            -(((tmp_tm.tv_sec - connection_tm.tv_sec) * 1000000) +
                ((tmp_tm.tv_nsec - connection_tm.tv_nsec) / 1000));
    }

    if ((usec_ltncy > 0) && (usec_ltncy < 1000000L)) {
        SLEEP(0, usec_ltncy * 1000);
    }
}

void cls_netcam::handler_reconnect()
{
    int retcd, slp_dur;

    if (service == "file") {
        filelist_load();
        MOTION_LOG(NTC, NO_ERRNO
            ,_("%s:Processing file: %s")
            ,cameratype.c_str(), path.c_str());
    } else if ((status == NETCAM_CONNECTED) ||
        (status == NETCAM_READINGIMAGE)) {
        MOTION_LOG(NTC, NO_ERRNO
            ,_("%s:Reconnecting with camera....")
            ,cameratype.c_str());
    }
    status = NETCAM_RECONNECTING;

    if (passthrough == true) {
        cam->event_stop = true;
    }

    retcd = connect();
    if (retcd < 0) {
        if (reconnect_count < 100) {
            reconnect_count++;
        } else {
            if (reconnect_count >= 500) {
                MOTION_LOG(NTC, NO_ERRNO
                    ,_("%s:Camera did not reconnect.")
                    , cameratype.c_str());
                MOTION_LOG(NTC, NO_ERRNO
                    ,_("%s:Checking for camera every 2 hours.")
                    ,cameratype.c_str());
                slp_dur = 7200;
            } else if (reconnect_count >= 200) {
                MOTION_LOG(NTC, NO_ERRNO
                    ,_("%s:Camera did not reconnect.")
                    , cameratype.c_str());
                MOTION_LOG(NTC, NO_ERRNO
                    ,_("%s:Checking for camera every 10 minutes.")
                    ,cameratype.c_str());
                reconnect_count++;
                slp_dur = 600;
            } else {
                MOTION_LOG(NTC, NO_ERRNO
                    ,_("%s:Camera did not reconnect.")
                    , cameratype.c_str());
                MOTION_LOG(NTC, NO_ERRNO
                    ,_("%s:Checking for camera every 10 seconds.")
                    ,cameratype.c_str());
                reconnect_count++;
                slp_dur = 10;
            }
            cam->watchdog = slp_dur + (cam->cfg->watchdog_tmo * 3);

            while ((cam->handler_stop == false) && (slp_dur > 0)) {
                SLEEP(1, 0);
                slp_dur--;
            }

            cam->watchdog = (cam->cfg->watchdog_tmo * 3);

        }
    } else {
        reconnect_count = 0;
    }
}

void cls_netcam::handler()
{
    handler_running = true;

    mythreadname_set("nc", threadnbr, camera_name.c_str());

    MOTION_LOG(NTC, NO_ERRNO
        ,_("%s:Camera handler started")
        ,cameratype.c_str());

    while (handler_stop == false) {
        if (format_context == nullptr) {
            /* We have disconnected.  Try to reconnect */
            clock_gettime(CLOCK_MONOTONIC, &frame_prev_tm);
            handler_reconnect();
            continue;
        } else {
            /* We think we are connected...*/
            clock_gettime(CLOCK_MONOTONIC, &frame_prev_tm);
            if (read_image() < 0) {
                /* We are not connected or got bad image.*/
                if (handler_stop == false) {
                    handler_reconnect();
                }
                continue;
            }
            if (last_stream_index == video_stream_index) {
                handler_wait();
            }
        }
    }

    MOTION_LOG(INF, NO_ERRNO
        ,_("%s:Camera handler stopped"),cameratype.c_str());
    handler_running = false;
    pthread_exit(nullptr);

}

void cls_netcam::handler_startup()
{
    int wait_counter, retcd;
    pthread_attr_t thread_attr;

    if (handler_running == false) {
        handler_running = true;
        handler_stop = false;
        pthread_attr_init(&thread_attr);
        pthread_attr_setdetachstate(&thread_attr, PTHREAD_CREATE_DETACHED);
        retcd = pthread_create(&handler_thread, &thread_attr, &netcam_handler, this);
        if (retcd != 0) {
            MOTION_LOG(WRN, NO_ERRNO,_("Unable to start camera thread."));
            handler_running = false;
            handler_stop = true;
            return;
        }
        pthread_attr_destroy(&thread_attr);
    }

    /* Now give a few tries to check that an image has been captured.
     * This ensures that by the time the setup routine exits, the
     * handler is completely set up and has images available
     */
    wait_counter = 60;
    while (wait_counter > 0) {
        pthread_mutex_lock(&mutex);
            if (img_latest->ptr != nullptr ) {
                wait_counter = -1;
            }
        pthread_mutex_unlock(&mutex);
        if (wait_counter > 0 ) {
            MOTION_LOG(INF, NO_ERRNO
                ,_("%s:Waiting for first image from the handler.")
                ,cameratype.c_str());
            SLEEP(0,5000000);
            wait_counter--;
        }
    }

}

void cls_netcam::handler_shutdown()
{
    int waitcnt;

    idur = 0;
    handler_stop = true;

    if (handler_running == true) {
        MOTION_LOG(INF, NO_ERRNO
            ,_("%s:Shutting down network camera.")
            ,cameratype.c_str());
        waitcnt = 0;
        while ((handler_running == true) && (waitcnt < cam->cfg->watchdog_tmo)){
            SLEEP(1,0)
            waitcnt++;
        }
        if (waitcnt == cam->cfg->watchdog_tmo) {
            MOTION_LOG(ERR, NO_ERRNO
                , _("Normal shutdown of camera failed"));
            if (cam->cfg->watchdog_kill > 0) {
                MOTION_LOG(ERR, NO_ERRNO
                    ,_("Waiting additional %d seconds (watchdog_kill).")
                    ,cam->cfg->watchdog_kill);
                waitcnt = 0;
                while ((handler_running == true) && (waitcnt < cam->cfg->watchdog_kill)){
                    SLEEP(1,0)
                    waitcnt++;
                }
                if (waitcnt == cam->cfg->watchdog_kill) {
                    MOTION_LOG(ERR, NO_ERRNO
                        , _("No response to shutdown.  Killing it."));
                    MOTION_LOG(ERR, NO_ERRNO
                        , _("Memory leaks will occur."));
                    pthread_kill(handler_thread, SIGVTALRM);
                }
            } else {
                MOTION_LOG(ERR, NO_ERRNO
                    , _("watchdog_kill set to terminate application."));
                exit(1);
            }
        }
        handler_running = false;
    }

    context_close();

    if (img_latest != nullptr) {
        myfree(img_latest->ptr);
        myfree(img_latest);
        img_latest = nullptr;
    }

    if (img_recv != nullptr) {
        myfree(img_recv->ptr);
        myfree(img_recv);
        img_recv   = nullptr;
    }

    cam->device_status = STATUS_CLOSED;
    status = NETCAM_NOTCONNECTED;
    MOTION_LOG(NTC, NO_ERRNO
        ,_("%s:Shut down complete.")
        ,cameratype.c_str());

}

void cls_netcam::netcam_start()
{
    int retcd;

    if (cam->handler_stop == true) {
        return;
    }

    handler_running = false;
    handler_stop = false;

    if (high_resolution == false) {
        MOTION_LOG(NTC, NO_ERRNO,_("Norm: Opening Netcam"));
    } else {
        MOTION_LOG(NTC, NO_ERRNO,_("High: Opening Netcam"));
    }
    cam->watchdog = cam->cfg->watchdog_tmo * 3; /* 3 is arbitrary multiplier to give startup more time*/
    set_parms();
    if (service == "file") {
        retcd = connect();
        while ((retcd != 0) &&
            (filenbr < (int)filelist.size())) {
            filelist_load();
            retcd = connect();
        }
        if (retcd != 0) {
            handler_shutdown();
            return;
        }
    } else {
        if (connect() != 0) {
            handler_shutdown();
            return;
        }
    }
    cam->watchdog = cam->cfg->watchdog_tmo * 3; /* 3 is arbitrary multiplier to give startup more time*/
    if (read_image() != 0) {
        MOTION_LOG(NTC, NO_ERRNO
            ,_("Failed trying to read first image"));
        handler_shutdown();
        return;
    }
    cam->watchdog = cam->cfg->watchdog_tmo * 3; /* 3 is arbitrary multiplier to give startup more time*/
    /* When running dual, there seems to be contamination across norm/high with codec functions. */
    context_close();       /* Close in this thread to open it again within handler thread */
    status = NETCAM_RECONNECTING;      /* Set as reconnecting to avoid excess messages when starting */
    first_image = false;             /* Set flag that we are not processing our first image */

    cam->watchdog = cam->cfg->watchdog_tmo * 3; /* 3 is arbitrary multiplier to give startup more time*/
    handler_startup();

    cam->device_status = STATUS_OPENED;

}

void cls_netcam::netcam_stop()
{
    handler_shutdown();
}

void cls_netcam::noimage()
{
    int slp_dur;

    if (handler_running == false ) {
        if (reconnect_count >= 500) {
            MOTION_LOG(NTC, NO_ERRNO,_("Camera did not reconnect."));
            MOTION_LOG(NTC, NO_ERRNO,_("Checking for camera every 2 hours."));
            slp_dur = 7200;
        } else if (reconnect_count >= 200) {
            MOTION_LOG(NTC, NO_ERRNO,_("Camera did not reconnect."));
            MOTION_LOG(NTC, NO_ERRNO,_("Checking for camera every 10 minutes."));
            reconnect_count++;
            slp_dur = 600;
        } else {
            MOTION_LOG(NTC, NO_ERRNO,_("Camera did not reconnect."));
            MOTION_LOG(NTC, NO_ERRNO,_("Checking for camera every 30 seconds."));
            reconnect_count++;
            slp_dur = 30;
        }
        netcam_stop();

        cam->watchdog = slp_dur + (cam->cfg->watchdog_tmo * 3);

        while ((cam->handler_stop == false) && (slp_dur > 0)) {
            SLEEP(1, 0);
            slp_dur--;
        }

        cam->watchdog = (cam->cfg->watchdog_tmo * 3);

        netcam_start();
    }
}

int cls_netcam::next(ctx_image_data *img_data)
{
    if ((status == NETCAM_RECONNECTING) ||
        (status == NETCAM_NOTCONNECTED)) {
        return CAPTURE_ATTEMPTED;
    }

    pthread_mutex_lock(&mutex);
        pktarray_resize();
        if (high_resolution == false) {
            memcpy(img_data->image_norm
                , img_latest->ptr
                , img_latest->used);
            img_data->idnbr_norm = idnbr;
        } else {
            img_data->idnbr_high = idnbr;
            if (cam->netcam_high->passthrough == false) {
                memcpy(img_data->image_high
                    , img_latest->ptr
                    , img_latest->used);
            }
        }
    pthread_mutex_unlock(&mutex);

    return CAPTURE_SUCCESS;
}

void cls_netcam::params_update()
{
    int indx, indx2;
    bool chgnew;

    /*copy from prm_s to params and restart.  (nothing can be dyamically updated right now)*/
    for (indx=0;indx<prm_s->params_cnt;indx++) {
        chgnew = true;
        for (indx2=0;indx2<params->params_cnt;indx2++) {
            if ((prm_s->params_array[indx].param_name == params->params_array[indx2].param_name) &&
                (prm_s->params_array[indx].param_value == params->params_array[indx2].param_value)) {
                chgnew = false;
            }
        }
        if (chgnew == true) {
            util_parms_add(params,prm_s->params_array[indx]);
            cam->restart = true;
        }
    }

}

cls_netcam::cls_netcam(cls_camera *p_cam, bool p_is_high)
{
    cam = p_cam;
    high_resolution = p_is_high;
    reconnect_count = 0;
    cameratype = "";

    pthread_mutex_init(&mutex, nullptr);
    pthread_mutex_init(&mutex_pktarray, nullptr);
    pthread_mutex_init(&mutex_transfer, nullptr);

}

cls_netcam::~cls_netcam()
{
    handler_shutdown();

    pthread_mutex_destroy(&mutex);
    pthread_mutex_destroy(&mutex_pktarray);
    pthread_mutex_destroy(&mutex_transfer);

}

