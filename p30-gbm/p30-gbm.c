/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/ioctl.h>
#include <linux/dma-heap.h>
#include <gbm.h>
#include <gbm_backend_abi.h>

/* Delegate to Mesa, adding a single linear allocation fallback only for NV12.
 * This backend is selected by the Chrome desktop entry, never system-wide. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct gbm_backend backend;
static const struct gbm_backend *dri;
static typeof(((struct gbm_device *)0)->v0.bo_create) orig;
static struct gbm_bo *create(struct gbm_device *d, uint32_t w, uint32_t h,
    uint32_t fmt, uint32_t use, const uint64_t *mods, unsigned count)
{
    struct gbm_bo *bo = orig(d,w,h,fmt,use,mods,count);
    if (fmt != GBM_FORMAT_NV12 || bo || !w || !h || w>1920 || h>1088)
        return bo;
    if (count) {
        unsigned i=0;
        while (i<count && mods[i]!=0) ++i;
        if (i==count) return NULL;
    }
    unsigned stride=(w+63)&~63u, off=stride*((h+15)&~15u);
    int heap=open("/dev/dma_heap/system",O_RDWR|O_CLOEXEC);
    if (heap<0) return NULL;
    struct dma_heap_allocation_data a={.len=(off*3/2+4095)&~4095u,.fd_flags=O_RDWR|O_CLOEXEC};
    int rc=ioctl(heap,DMA_HEAP_IOCTL_ALLOC,&a);
    close(heap);
    if (rc<0) return NULL;
    struct gbm_import_fd_modifier_data data={
        .width=w,.height=h,.format=fmt,.num_fds=2,.fds={a.fd,a.fd},
        .strides={stride,stride},.offsets={0,off},.modifier=0};
    bo=d->v0.bo_import(d,GBM_BO_IMPORT_FD_MODIFIER,&data,GBM_BO_USE_LINEAR);
    close(a.fd);
    return bo;
}
static struct gbm_device *device(int fd,uint32_t ver)
{
    struct gbm_device *d=dri->v0.create_device(fd,ver);
    if (d) {
        pthread_mutex_lock(&lock);
        if (!orig) orig=d->v0.bo_create;
        if (orig && d->v0.bo_create==orig) d->v0.bo_create=create;
        pthread_mutex_unlock(&lock);
    }
    return d;
}
const struct gbm_backend *gbmint_get_backend(const struct gbm_core *core)
{
    pthread_mutex_lock(&lock);
    if (dri) goto done;
    void *lib=dlopen("/usr/lib/gbm/dri_gbm.so",RTLD_NOW|RTLD_LOCAL);
    if (!lib) goto done;
    GBM_GET_BACKEND_PROC_PTR get=dlsym(lib,"gbmint_get_backend");
    if (!get || !(dri=get(core))) { dlclose(lib); goto done; }
    backend=*dri;
    backend.v0.create_device=device;
done:
    pthread_mutex_unlock(&lock);
    return dri ? &backend : NULL;
}
