// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
#include <thread>

/* One private V4L2 pair per camera. No physical addresses or register access.
 */
class P30Isp {
  struct Queue {
    int fd = -1;
    v4l2_buf_type type;
    unsigned stride = 0, length = 0, size = 0;
    void *mem = MAP_FAILED;
    bool streaming = false;
    void stop() {
      if (streaming)
        ioctl(fd, VIDIOC_STREAMOFF, &type);
      streaming = false;
    }
    ~Queue() {
      stop();
      if (mem != MAP_FAILED)
        munmap(mem, length);
      if (fd >= 0)
        close(fd);
    }
    bool setup(const char *name, v4l2_buf_type t, unsigned w, unsigned h,
               unsigned fmt) {
      type = t;
      for (int i = 0; i < 64; i++) {
        char path[64], label[64] = {};
        snprintf(path, sizeof(path), "/sys/class/video4linux/video%d/name", i);
        FILE *f = fopen(path, "r");
        if (!f)
          continue;
        int n = fscanf(f, "%63s", label);
        fclose(f);
        if (n != 1 || strcmp(label, name))
          continue;
        snprintf(path, sizeof(path), "/dev/video%d", i);
        fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        break;
      }
      if (fd < 0)
        return false;
      v4l2_format format{};
      format.type = t;
      auto &p = format.fmt.pix_mp;
      p.width = w;
      p.height = h;
      p.pixelformat = fmt;
      p.field = V4L2_FIELD_NONE;
      if (ioctl(fd, VIDIOC_S_FMT, &format) < 0 || p.width != w ||
          p.height != h || p.pixelformat != fmt || p.num_planes != 1)
        return false;
      stride = p.plane_fmt[0].bytesperline;
      size = p.plane_fmt[0].sizeimage;
      if (stride < (fmt == V4L2_PIX_FMT_NV12 ? w : w * 5 / 4) ||
          size < stride * (fmt == V4L2_PIX_FMT_NV12 ? h * 3 / 2 : h))
        return false;
      v4l2_requestbuffers r{};
      r.count = 1;
      r.type = t;
      r.memory = V4L2_MEMORY_MMAP;
      if (ioctl(fd, VIDIOC_REQBUFS, &r) < 0 || !r.count)
        return false;
      v4l2_buffer b{};
      v4l2_plane plane{};
      b.type = t;
      b.memory = r.memory;
      b.length = 1;
      b.m.planes = &plane;
      if (ioctl(fd, VIDIOC_QUERYBUF, &b) < 0 || plane.length < size)
        return false;
      length = plane.length;
      mem = mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
                 plane.m.mem_offset);
      return mem != MAP_FAILED;
    }
    bool queue() {
      v4l2_buffer b{};
      v4l2_plane plane{};
      b.type = type;
      b.memory = V4L2_MEMORY_MMAP;
      b.length = 1;
      b.m.planes = &plane;
      plane.length = length;
      if (V4L2_TYPE_IS_OUTPUT(type))
        plane.bytesused = size;
      if (ioctl(fd, VIDIOC_QBUF, &b) < 0)
        return false;
      if (!streaming && ioctl(fd, VIDIOC_STREAMON, &type) < 0)
        return false;
      streaming = true;
      return true;
    }
    bool done() {
      pollfd p{fd, short(V4L2_TYPE_IS_OUTPUT(type) ? POLLOUT : POLLIN), 0};
      if (poll(&p, 1, 150) != 1)
        return false;
      v4l2_buffer b{};
      v4l2_plane plane{};
      b.type = type;
      b.memory = V4L2_MEMORY_MMAP;
      b.length = 1;
      b.m.planes = &plane;
      return ioctl(fd, VIDIOC_DQBUF, &b) == 0 && !b.index &&
             !(b.flags & V4L2_BUF_FLAG_ERROR) &&
             (V4L2_TYPE_IS_OUTPUT(type) || plane.bytesused >= size);
    }
  } in, out;
  bool stalled = false;
  // The 2541b59de driver leaves ISP_AXI_STOP asserted until runtime resume.
  static bool ready() {
    for (unsigned attempt = 0; attempt < 40; attempt++) {
      FILE *f = fopen("/sys/bus/platform/devices/3a000000.isp/power/runtime_status", "r");
      if (!f)
        return false;
      char state[32] = {};
      int n = fscanf(f, "%31s", state);
      fclose(f);
      if (n == 1 && !strcmp(state, "suspended"))
        return true;
      usleep(10000);
    }
    return false;
  }
  unsigned width = 0, height = 0, format = 0;

public:
  P30Isp() = default;
  ~P30Isp() {
    // On a stalled frame, vb2 cannot return either buffer until both
    // streams stop. Each video node has a separate queue lock.
    if (in.streaming && out.streaming && stalled) {
      std::thread other([this] { in.stop(); });
      out.stop();
      other.join();
    }
  }
  P30Isp(const P30Isp &) = delete;
  P30Isp &operator=(const P30Isp &) = delete;
  bool process(const unsigned char *raw, unsigned pitch, unsigned w, unsigned h,
               unsigned fmt, std::vector<unsigned char> &nv) {
    if (!w || !h || w % 4 || h % 2 || w > 2592 || h > 1944 || pitch < w * 5 / 4)
      return false;
    if (in.fd >= 0 && (width != w || height != h || format != fmt))
      return false;
    if (in.fd < 0 &&
        (!ready() || !in.setup("sprd_isp_1_input", V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE, w, h,
                   fmt) ||
         !out.setup("sprd_isp_1_output", V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE, w,
                    h, V4L2_PIX_FMT_NV12)))
      return false;
    width = w;
    height = h;
    format = fmt;
    for (unsigned y = 0; y < h; y++)
      memcpy(static_cast<unsigned char *>(in.mem) + in.stride * y,
             raw + pitch * y, w * 5 / 4);
    stalled = true;
    if (!out.queue() || !in.queue() || !out.done() || !in.done())
      return false;
    stalled = false;
    nv.resize(w * h * 3 / 2);
    for (unsigned y = 0; y < h * 3 / 2; y++)
      memcpy(nv.data() + w * y,
             static_cast<unsigned char *>(out.mem) + out.stride * y, w);
    return true;
  }
};
