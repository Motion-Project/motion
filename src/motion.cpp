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
#include "conf.hpp"
#include "schedule.hpp"
#include "camera.hpp"
#include "sound.hpp"
#include "dbse.hpp"
#include "webu.hpp"
#include "webu_allcam.hpp"
#include "video_v4l2.hpp"
#include "movie.hpp"
#include "netcam.hpp"

enum MOTION_SIGNAL motsignal;

/** Handle signals sent */
static void sig_handler(int signo)
{
    /*The FALLTHROUGH is a special comment required by compiler.  Do not edit it*/
    switch(signo) {
    case SIGALRM:
        motsignal = MOTION_SIGNAL_ALARM;
        break;
    case SIGUSR1:
        motsignal = MOTION_SIGNAL_USR1;
        break;
    case SIGHUP:
        motsignal = MOTION_SIGNAL_SIGHUP;
        break;
    case SIGINT:
        /*FALLTHROUGH*/
    case SIGQUIT:
        /*FALLTHROUGH*/
    case SIGTERM:
        motsignal = MOTION_SIGNAL_SIGTERM;
        break;
    case SIGSEGV:
        exit(0);
    case SIGVTALRM:
        pthread_exit(NULL);
        break;
    }
}

/**  POSIX compliant replacement of the signal(SIGCHLD, SIG_IGN). */
static void sigchild_handler(int signo)
{
    (void)signo;
    #ifdef WNOHANG
        while (waitpid(-1, NULL, WNOHANG) > 0) {};
    #endif /* WNOHANG */
}

/** Attach handlers to a number of signals that Motion need to catch. */
static void setup_signals(void)
{
    struct sigaction sig_handler_action;
    struct sigaction sigchild_action;

    #ifdef SA_NOCLDWAIT
        sigchild_action.sa_flags = SA_NOCLDWAIT;
    #else
        sigchild_action.sa_flags = 0;
    #endif

    sigchild_action.sa_handler = sigchild_handler;
    sigemptyset(&sigchild_action.sa_mask);

    #ifdef SA_RESTART
        sig_handler_action.sa_flags = SA_RESTART;
    #else
        sig_handler_action.sa_flags = 0;
    #endif

    sig_handler_action.sa_handler = sig_handler;
    sigemptyset(&sig_handler_action.sa_mask);

    /* Enable automatic zombie reaping */
    sigaction(SIGCHLD, &sigchild_action, NULL);
    sigaction(SIGPIPE, &sigchild_action, NULL);
    sigaction(SIGALRM, &sig_handler_action, NULL);
    sigaction(SIGHUP, &sig_handler_action, NULL);
    sigaction(SIGINT, &sig_handler_action, NULL);
    sigaction(SIGQUIT, &sig_handler_action, NULL);
    sigaction(SIGTERM, &sig_handler_action, NULL);
    sigaction(SIGUSR1, &sig_handler_action, NULL);

    /* use SIGVTALRM as a way to break out of the ioctl, don't restart */
    sig_handler_action.sa_flags = 0;
    sigaction(SIGVTALRM, &sig_handler_action, NULL);
}

void cls_motapp::signal_process()
{
    int indx;

    switch(motsignal){
    case MOTION_SIGNAL_ALARM:       /* Trigger snapshot */
        for (indx=0; indx<cam_cnt; indx++) {
            cam_list[indx]->action_snapshot = true;
        }
        break;
    case MOTION_SIGNAL_USR1:        /* Trigger the end of a event */
        for (indx=0; indx<cam_cnt; indx++) {
            cam_list[indx]->event_stop = true;
        }
        break;
    case MOTION_SIGNAL_SIGHUP:      /* Reload the parameters and restart*/
        MOTION_LOG(NTC, NO_ERRNO
                ,_("Reloading parameters"));
        reload_all = true;
        /*FALLTHROUGH*/
    case MOTION_SIGNAL_SIGTERM:     /* Quit application */
        dbse->finish = true;
        dbse->restart = false;
        dbse->handler_stop = true;

        for (indx=0; indx<webu_cnt; indx++) {
            webu_list[indx]->finish = true;
            webu_list[indx]->restart = false;
        }

        for (indx=0; indx<snd_cnt; indx++) {
            snd_list[indx]->restart = false;
            snd_list[indx]->handler_stop = true;
        }
        for (indx=0; indx<snd_cnt; indx++) {
            snd_list[indx]->handler_shutdown();
            snd_list[indx]->finish = true;
        }

        for (indx=0; indx<cam_cnt; indx++) {
            cam_list[indx]->event_stop = true;
            cam_list[indx]->restart = false;
            cam_list[indx]->handler_stop = true;
            cam_list[indx]->finish = true;
            if (cam_list[indx]->camera_type == CAMERA_TYPE_NETCAM) {
                if (cam_list[indx]->netcam != nullptr) {
                    cam_list[indx]->netcam->idur = 0;
                }
                if (cam_list[indx]->netcam_high != nullptr) {
                    cam_list[indx]->netcam_high->idur = 0;
                }
            }
        }
        for (indx=0; indx<cam_cnt; indx++) {
            cam_list[indx]->handler_shutdown();
        }

    default:
        break;
    }
    motsignal = MOTION_SIGNAL_NONE;
}

void cls_motapp::pid_write()
{
    FILE *pidf = NULL;

    if (cfg->pid_file != "") {
        pidf = myfopen(cfg->pid_file.c_str(), "w+e");
        if (pidf) {
            (void)fprintf(pidf, "%d\n", getpid());
            myfclose(pidf);
            MOTION_LOG(NTC, NO_ERRNO
                ,_("Created process id file %s. Process ID is %d")
                ,cfg->pid_file.c_str(), getpid());
        } else {
            MOTION_LOG(EMG, SHOW_ERRNO
                , _("Cannot create process id file (pid file) %s")
                , cfg->pid_file.c_str());
        }
    }

    MOTION_LOG(NTC, NO_ERRNO,_("Motion pid: %d"), getpid());

}

/** Remove the process id file ( pid file ) before Motion exit. */
void cls_motapp::pid_remove()
{
    if ((cfg->pid_file != "") &&
        (reload_all == false)) {
        if (!unlink(cfg->pid_file.c_str())) {
            MOTION_LOG(NTC, NO_ERRNO, _("Removed process id file (pid file)."));
        } else{
            MOTION_LOG(ERR, SHOW_ERRNO, _("Error removing pid file"));
        }
    }
}

void cls_motapp::daemon()
{
    int fd;
    struct sigaction sig_ign_action;

    #ifdef SA_RESTART
        sig_ign_action.sa_flags = SA_RESTART;
    #else
        sig_ign_action.sa_flags = 0;
    #endif

    sig_ign_action.sa_handler = SIG_IGN;
    sigemptyset(&sig_ign_action.sa_mask);

    if (fork()) {
        MOTION_LOG(NTC, NO_ERRNO, _("Motion going to daemon mode"));
        exit(0);
    }

    /*
     * Changing dir to root enables people to unmount a disk
     * without having to stop Motion
     */
    if (chdir("/")) {
        MOTION_LOG(ERR, SHOW_ERRNO, _("Could not change directory"));
    }

    #if (defined(BSD) && !defined(__APPLE__))
        setpgrp(0, getpid());
    #else
        setpgrp();
    #endif

    if ((fd = open("/dev/tty", O_RDWR|O_CLOEXEC)) >= 0) {
        ioctl(fd, TIOCNOTTY, NULL);
        close(fd);
    }

    setsid();

    fd = open("/dev/null", O_RDONLY|O_CLOEXEC);
    if (fd != -1) {
        dup2(fd, STDIN_FILENO);
        close(fd);
    }

    fd = open("/dev/null", O_WRONLY|O_CLOEXEC);
    if (fd != -1) {
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        close(fd);
    }

    sigaction(SIGTTOU, &sig_ign_action, NULL);
    sigaction(SIGTTIN, &sig_ign_action, NULL);
    sigaction(SIGTSTP, &sig_ign_action, NULL);
}

void cls_motapp::av_init()
{
    MOTION_LOG(NTC, NO_ERRNO, _("libavcodec  version %d.%d.%d")
        , LIBAVCODEC_VERSION_MAJOR, LIBAVCODEC_VERSION_MINOR, LIBAVCODEC_VERSION_MICRO);
    MOTION_LOG(NTC, NO_ERRNO, _("libavformat version %d.%d.%d")
        , LIBAVFORMAT_VERSION_MAJOR, LIBAVFORMAT_VERSION_MINOR, LIBAVFORMAT_VERSION_MICRO);

    #if (MYFFVER < 58000)
        av_register_all();
        avcodec_register_all();
    #endif

    avformat_network_init();
    avdevice_register_all();
}

void cls_motapp::av_deinit()
{
    avformat_network_deinit();
}

void cls_motapp::ntc()
{
    #ifdef HAVE_V4L2
        MOTION_LOG(DBG, NO_ERRNO,_("v4l2   : available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("v4l2   : not available"));
    #endif

    #ifdef HAVE_WEBP
        MOTION_LOG(DBG, NO_ERRNO,_("webp   : available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("webp   : not available"));
    #endif

    #ifdef HAVE_LIBCAM
        MOTION_LOG(DBG, NO_ERRNO,_("libcam : available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("libcam : not available"));
    #endif

    #ifdef HAVE_MYSQL
        MOTION_LOG(DBG, NO_ERRNO,_("mysql  : available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("mysql  : not available"));
    #endif

    #ifdef HAVE_MARIADB
        MOTION_LOG(DBG, NO_ERRNO,_("MariaDB: available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("MariaDB: not available"));
    #endif

    #ifdef HAVE_SQLITE3
        MOTION_LOG(DBG, NO_ERRNO,_("sqlite3: available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("sqlite3: not available"));
    #endif

    #ifdef HAVE_PGSQL
        MOTION_LOG(DBG, NO_ERRNO,_("pgsql  : available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("pgsql  : not available"));
    #endif

    #ifdef ENABLE_NLS
        MOTION_LOG(DBG, NO_ERRNO,_("nls    : available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("nls    : not available"));
    #endif

    #ifdef HAVE_ALSA
        MOTION_LOG(DBG, NO_ERRNO,_("alsa   : available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("alsa   : not available"));
    #endif

    #ifdef HAVE_FFTW3
        MOTION_LOG(DBG, NO_ERRNO,_("fftw3  : available"));
    #else
        MOTION_LOG(DBG, NO_ERRNO,_("fftw3  : not available"));
    #endif

}

/* Check for whether any cams are locked */
void cls_motapp::watchdog(uint camindx)
{
    int indx;

    if (cam_list[camindx]->handler_running == false) {
        return;
    }

    cam_list[camindx]->watchdog--;
    if (cam_list[camindx]->watchdog > 0) {
        return;
    }

    MOTION_LOG(ERR, NO_ERRNO
        , _("Camera %d - Watchdog timeout.")
        , cam_list[camindx]->cfg->device_id);

    /* Shut down all the cameras */
    for (indx=0; indx<cam_cnt; indx++) {
        cam_list[indx]->event_stop = true;
        pthread_mutex_unlock(&mutex_camlst);
        pthread_mutex_unlock(&mutex_post);
        pthread_mutex_unlock(&dbse->mutex_dbse);
        pthread_mutex_unlock(&cam_list[indx]->stream.mutex);

        if ((cam_list[indx]->camera_type == CAMERA_TYPE_NETCAM) &&
            (cam_list[indx]->netcam != nullptr)) {
            pthread_mutex_unlock(&cam_list[indx]->netcam->mutex);
            pthread_mutex_unlock(&cam_list[indx]->netcam->mutex_pktarray);
            pthread_mutex_unlock(&cam_list[indx]->netcam->mutex_transfer);
            cam_list[indx]->netcam->handler_stop = true;
        }
        if ((cam_list[indx]->camera_type == CAMERA_TYPE_NETCAM) &&
            (cam_list[indx]->netcam_high != nullptr)) {
            pthread_mutex_unlock(&cam_list[indx]->netcam_high->mutex);
            pthread_mutex_unlock(&cam_list[indx]->netcam_high->mutex_pktarray);
            pthread_mutex_unlock(&cam_list[indx]->netcam_high->mutex_transfer);
            cam_list[indx]->netcam_high->handler_stop = true;
        }

        cam_list[indx]->handler_shutdown();
        if (motsignal != MOTION_SIGNAL_SIGTERM) {
            cam_list[indx]->handler_stop = false;   /*Trigger a restart*/
        }
    }

}

void cls_motapp::check_restart()
{
    std::string parm_pid_org, parm_pid_new;
    int indx1, indx2;

    pthread_mutex_lock(&mutex_post);
    if (motlog->restart == true) {
        MOTION_LOG(NTC, NO_ERRNO, _("Restarting log"));

        cfg->edit_get("pid_file",parm_pid_org, PARM_CAT_00);
        conf_src->edit_get("pid_file",parm_pid_new, PARM_CAT_00);
        if (parm_pid_org != parm_pid_new) {
            pid_remove();
        }

        motlog->shutdown();
        cfg->config_copy(conf_src, PARM_CAT_00);
        motlog->startup();

        i18n_set(cfg->native_language);
        if (parm_pid_org != parm_pid_new) {
            pid_write();
        }
        motlog->restart = false;
        MOTION_LOG(NTC, NO_ERRNO, _("Restarted log"));
    }

    if (dbse->restart == true) {
        MOTION_LOG(NTC, NO_ERRNO, _("Restarting database"));
        pthread_mutex_lock(&dbse->mutex_dbse);
            dbse->shutdown();
            cfg->config_copy(conf_src, PARM_CAT_15);
            dbse->startup();
        pthread_mutex_unlock(&dbse->mutex_dbse);
        dbse->restart = false;
        MOTION_LOG(NTC, NO_ERRNO, _("Restarted database"));
    }

    for (indx1=0; indx1<webu_cnt; indx1++) {
        if (webu_list[indx1]->restart == true) {
            MOTION_LOG(NTC, NO_ERRNO
                , _("Restarting webcontrol on port %d")
                , webu_list[indx1]->cfg->webcontrol_port);
            webu_list[indx1]->shutdown();
            if (webu_list[indx1]->cfg == cfg) {
                cfg->config_copy(conf_src, PARM_CAT_13);
                cfg->config_copy(conf_src, PARM_CAT_14);
                webu_list[indx1]->cfg = cfg;
            }
            for (indx2=0; indx2<cam_cnt; indx2++) {
                if (cam_list[indx2]->cfg == webu_list[indx1]->cfg) {
                    cam_list[indx2]->cfg->config_copy(cam_list[indx2]->conf_src,PARM_CAT_13);
                    cam_list[indx2]->cfg->config_copy(cam_list[indx2]->conf_src,PARM_CAT_14);
                    webu_list[indx1]->cfg = cam_list[indx2]->cfg;
                }
            }
            webu_list[indx1]->webuindx = indx1;
            webu_list[indx1]->startup();
            webu_list[indx1]->restart = false;
            MOTION_LOG(NTC, NO_ERRNO
                , _("Restarted webcontrol on port %d")
                , webu_list[indx1]->cfg->webcontrol_port);
        }
    }
    pthread_mutex_unlock(&mutex_post);

}

bool cls_motapp::check_devices()
{
    int indx;
    bool retcd;

    for (indx=0; indx<cam_cnt; indx++) {
        watchdog(indx);
    }

    retcd = false;
    for (indx=0; indx<cam_cnt; indx++) {
        if (cam_list[indx]->finish == false) {
            retcd = true;
        }
        if ((cam_list[indx]->handler_stop == false) &&
            (cam_list[indx]->handler_running == false)) {
            cam_list[indx]->handler_startup();
            retcd = true;
        }
    }
    for (indx=0; indx<snd_cnt; indx++) {
        if (snd_list[indx]->finish == false) {
            retcd = true;
        }
        if ((snd_list[indx]->handler_stop == false) &&
            (snd_list[indx]->handler_running == false)) {
            snd_list[indx]->handler_startup();
            retcd = true;
        }
    }

    for (indx=0; indx<webu_cnt; indx++) {
        if ((webu_list[indx]->finish == false) &&
            (webu_list[indx]->wb_daemon != NULL)) {
            retcd = true;
        }
    }

    return retcd;

}

void cls_motapp::init_webu()
{
    int indx1, indx2;
    cls_webu *p_webu;
    bool dup;

    p_webu = nullptr;

    webu_list.clear();

    if (cfg->webcontrol_port != 0) {
        p_webu = new cls_webu(this, cfg);
        webu_list.push_back(p_webu);
        webu_cnt = (int)webu_list.size();
    }

    for (indx1=0; indx1<cam_cnt; indx1++) {
        dup = false;
        if (cam_list[indx1]->cfg->webcontrol_port == cfg->webcontrol_port){
            dup = true;
        } else {
            for (indx2=0; indx2<indx1; indx2++) {
                if (cam_list[indx1]->cfg->webcontrol_port ==
                    cam_list[indx2]->cfg->webcontrol_port) {
                    dup = true;
                }
            }
        }
        if (dup == false) {
            p_webu = new cls_webu(this, cam_list[indx1]->cfg);
            webu_list.push_back(p_webu);
            webu_cnt = (int)webu_list.size();
        }
    }

    for (indx1=0; indx1<webu_cnt; indx1++) {
        webu_list[indx1]->webuindx = indx1;
        webu_list[indx1]->startup();
    }

}

void cls_motapp::init_libcam()
{
    #ifdef HAVE_LIBCAM
        int indx, retcd;
        libcam_mgr_started = false;
        for (indx=0;indx<cam_list.size();indx++) {
            if (cam_list[indx]->cfg->libcam_device != "") {
                libcam_mgr = std::make_unique<libcamera::CameraManager>();
                retcd = libcam_mgr->start();
                if (retcd != 0) {
                    MOTION_LOG(ERR, NO_ERRNO
                        ,_("Error starting camera manager.  Return code: %d")
                        ,retcd);
                }
                libcam_mgr_started = true;
                MOTION_LOG(NTC, NO_ERRNO,_("libcam_mgr started."));
                return;
            }
        }
    #endif

}

void cls_motapp::init(int p_argc, char *p_argv[])
{
    int indx;

    argc = p_argc;
    argv = p_argv;

    reload_all = false;
    pause_user = false;
    cam_add = false;
    cam_delete = -1;
    cam_cnt = 0;
    snd_cnt = 0;
    conf_src = nullptr;
    cfg = nullptr;
    dbse = nullptr;
    schedule = nullptr;
    cam_list.clear();
    snd_list.clear();

    pthread_mutex_init(&mutex_camlst, NULL);
    pthread_mutex_init(&mutex_post, NULL);

    conf_src = new cls_config(this);
    conf_src->init();

    cfg = new cls_config(this);
    cfg->config_copy(conf_src);

    motlog->startup();

    i18n_init(cfg->native_language_code);
    i18n_set(cfg->native_language);

    if (cfg->daemon) {
        daemon();
        MOTION_LOG(NTC, NO_ERRNO, _("Motion running as daemon process"));
    }

    cfg->config_log();

    pid_write();

    ntc();

    av_init();

    dbse = new cls_dbse(this);
    schedule = new cls_schedule(this);
    init_webu();
    init_libcam();

    if ((cam_cnt > 0) || (snd_cnt > 0)) {
        for (indx=0; indx<cam_cnt; indx++) {
            cam_list[indx]->handler_startup();
        }
        for (indx=0; indx<snd_cnt; indx++) {
            snd_list[indx]->handler_startup();
        }
    } else {
        MOTION_LOG(NTC, NO_ERRNO
            , _("No camera or sound configuration files specified."));
        MOTION_LOG(NTC, NO_ERRNO
            , _("Waiting for camera or sound configuration to be added via web control."));
    }

}

void cls_motapp::deinit()
{
    int indx;

    for (indx = 0; indx < webu_cnt;indx++) {
        webu_list[indx]->shutdown();
        mydelete(webu_list[indx]);
    }

    av_deinit();
    pid_remove();

    for (indx = 0; indx < cam_cnt;indx++) {
        cam_list[indx]->handler_shutdown();
        mydelete(cam_list[indx]);
    }

    for (indx = 0; indx < snd_cnt;indx++) {
        snd_list[indx]->handler_shutdown();
        mydelete(snd_list[indx]);
    }

    dbse->shutdown();
    mydelete(dbse);

    schedule->handler_shutdown();
    mydelete(schedule)

    mydelete(conf_src);
    mydelete(cfg);

    pthread_mutex_destroy(&mutex_camlst);
    pthread_mutex_destroy(&mutex_post);

    #ifdef HAVE_LIBCAM
        if (libcam_mgr_started == true) {
            libcam_mgr->stop();
            libcam_mgr_started = false;
        }
    #endif
}

/* Check for whether to add a new cam */
void cls_motapp::camera_add()
{
    cls_webu *webu;

    if (cam_add == false) {
        return;
    }

    /* Requests that read the camera lists hold mutex_post */
    pthread_mutex_lock(&mutex_post);

    pthread_mutex_lock(&mutex_camlst);
        cfg->camera_add("", false);
    pthread_mutex_unlock(&mutex_camlst);

    for (int indx = 0; indx < webu_cnt; indx++) {
        webu = webu_list[indx];
        if (webu->cfg == cfg) {
            pthread_mutex_lock(&webu->mutex_camlst);
                webu->cam_list.push_back(cam_list.back());
                webu->cam_cnt++;
                if (webu->allcam != nullptr) {
                    webu->allcam->reset = true;
                }
            pthread_mutex_unlock(&webu->mutex_camlst);
        }
    }

    pthread_mutex_unlock(&mutex_post);

    cam_add = false;

}

/* Check for whether to delete a new cam */
void cls_motapp::camera_delete()
{
    cls_camera  *cam;
    cls_webu    *webu;
    int indx, indx2, chk_indx;

    if (cam_delete < 0) {
        return;
    }

    if ((cam_delete >= cam_cnt) || (cam_cnt == 0)) {
        MOTION_LOG(NTC, NO_ERRNO
            , _("Invalid camera specified for deletion. %d"), cam_delete);
        cam_delete = -1;
        return;
    }

    cam = cam_list[cam_delete];

    MOTION_LOG(NTC, NO_ERRNO, _("Stopping %s device_id %d")
        , cam->cfg->device_name.c_str(), cam->cfg->device_id);

    cam->finish = true;
    cam->handler_shutdown();

    if (cam->handler_running == true) {
        MOTION_LOG(ERR, NO_ERRNO
            ,_("Error stopping camera.  Timed out shutting down"));
        cam_delete = -1;
        return;
    }
    MOTION_LOG(NTC, NO_ERRNO,_("Camera stopped"));
    /* Reverse sequence so we can remove elements*/
    for (indx = webu_cnt-1; indx >=0; indx--) {
        webu = webu_list[indx];
        if ((cam->cfg->webcontrol_port == webu->cfg->webcontrol_port) ||
            (webu->cfg == cfg)) {
            chk_indx = -1;
            for (indx2 = 0; indx2 < webu->cam_cnt; indx2++) {
                if (webu->cam_list[indx2] == cam) {
                    chk_indx = indx2;
                }
            }
            if (chk_indx != -1) {
                pthread_mutex_lock(&webu->mutex_camlst);
                    mydelete(webu->cam_list[chk_indx]);
                    webu->cam_list.erase(cam_list.begin() + chk_indx);
                    webu->cam_cnt--;
                pthread_mutex_unlock(&webu->mutex_camlst);
            }
            if (webu->cam_cnt == 0) {
                webu->shutdown();
                mydelete(webu);
                webu_list.erase(webu_list.begin() + indx);
                webu_cnt--;
            } else {
                if (webu->cfg == cam->cfg) {
                    /*The cfg used was is the cam being deleted so we need
                    to pick a different cfg for webcontrol.  Just use the
                    first camera at index 0.*/
                    webu->cfg = webu->cam_list[0]->cfg;
                    webu->shutdown();
                    webu->startup();
                }
                webu->allcam->reset = true;
            }
        }
    }

    pthread_mutex_lock(&mutex_camlst);
        mydelete(cam_list[cam_delete]);
        cam_list.erase(cam_list.begin() + cam_delete);
        cam_cnt--;
    pthread_mutex_unlock(&mutex_camlst);

    cam_delete = -1;

}

/** Main entry point of Motion. */
int main (int p_argc, char **p_argv)
{
    cls_motapp *app;

    setup_signals();

    app = new cls_motapp();
    motlog = new cls_log(app);

    mythreadname_set("mo",0,"");

    while (true) {
        app->init(p_argc, p_argv);
        while (app->check_devices()) {
            SLEEP(1, 0);
            if (motsignal != MOTION_SIGNAL_NONE) {
                app->signal_process();
            }
            app->camera_add();
            app->camera_delete();
            app->check_restart();
        }
        MOTION_LOG(NTC, NO_ERRNO, _("Motion devices finished"));
        if (app->reload_all) {
            app->deinit();
            app->reload_all = false;
        } else {
            break;
        }
    }

    app->deinit();

    MOTION_LOG(NTC, NO_ERRNO, _("Motion terminating"));

    mydelete(motlog);
    mydelete(app);

    return 0;
}

cls_motapp::cls_motapp()
{

}

cls_motapp::~cls_motapp()
{

}