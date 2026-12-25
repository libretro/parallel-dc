/* The Objective-C runtime of a frontend that has no Metal, for one of
 * another API's to load the core the Metal renderer is built into where
 * there is no such runtime (LD_PRELOAD, tools/metal/mtl_same.sh): none of
 * these is to be called there. */
#include <stdlib.h>
void objc_msgSend(void);
void *objc_getClass(const char *name);
void *sel_registerName(const char *name);
void *dispatch_data_create(const void *buffer, size_t size, void *queue, void *destructor);
void objc_msgSend(void) { abort(); }
void *objc_getClass(const char *name) { (void)name; abort(); return NULL; }
void *sel_registerName(const char *name) { (void)name; abort(); return NULL; }
void *dispatch_data_create(const void *buffer, size_t size, void *queue, void *destructor)
{
   (void)buffer; (void)size; (void)queue; (void)destructor;
   abort();
   return NULL;
}
