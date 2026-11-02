/* jni_proxy.c -- Java dynamic proxies (Unity's JNIBridge), reflected methods,
 * ClassLoader.findLibrary, and the two Android loopers the engine posts to.
 *
 * PROXIES. Native code implements Java interfaces through
 * bitter/jnibridge/JNIBridge (in the APK):
 *     Object newInterfaceProxy(long ptr, Class[] interfaces)
 *         -> java.lang.reflect.Proxy whose handler, for ANY method called on
 *            it, runs   native invoke(ptr, method.getDeclaringClass(), method, args)
 *            under a lock, or returns null once disableInterfaceProxy() set
 *            ptr to 0.
 * libunity's invoke (libunity+0xa7ec70) turns the Method back into a method
 * ID with JNI FromReflectedMethod and hands (class, methodID, args) to the C++
 * proxy, which compares it against the IDs it got from GetMethodID. So the
 * Method must wrap the interned JMethod of (interface, name, signature) --
 * which is what GetMethodID on that interface returns here. C# AndroidJavaProxy
 * (and so AndroidJavaRunnable) rides the same path, and also reads the name
 * via Method.getName().
 *
 * LOOPERS. Unity runs code on the Android UI thread with Activity.
 * runOnUiThread / new Handler(Looper.getMainLooper()).post, and on its own
 * thread with a Handler bound to that thread's looper. Nothing ran either
 * before, so anything waiting for such a callback waited for ever. Here:
 *   - the UI thread is a real thread (created through the bionic pthread shim
 *     so the Mono GC bridge sees it) draining a time-ordered queue, and the
 *     native ALooper it owns: Unity 6 takes that looper with ALooper_forThread
 *     in JNI_OnLoad and posts to it through pipes, so JNI_OnLoad and initJni
 *     run on this thread too, as they do on a phone (jni_looper_call_on_ui);
 *   - the engine thread (the one in dcr_boot's frame loop, "UnityMain" on a
 *     phone) drains its own queue between frames (jni_looper_run_engine()).
 *   - each HandlerThread is a real thread with a queue of its own. Unity 6 runs
 *     its Choreographer on one (for an Activity it always takes the Java one):
 *     new HandlerThread, new Handler(looper, callback), a Message to it, and it
 *     waits in the player's start-up until the callback has run.
 *     Choreographer.postFrameCallback queues doFrame on the calling thread's
 *     queue, one frame away.
 * Delivery follows Android: runOnUiThread on the UI thread runs at once,
 * everything else is queued.
 *
 * Native proxy objects are never released with JNIBridge.delete: a phone does
 * that from a GC finalizer at some unspecified later time, and doing it on a
 * refcount of ours would risk freeing one that is still in use. They are
 * small and few. MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "bionic.h"
#include "bionic_pthread.h"
#include "config.h"
#include "dcr_path.h"
#include "dcr_time.h"
#include "dcr_jni_unity.h"
#include "so_util.h"
#include "util.h"

int b_pthread_create(b_pthread_t *out, const b_pthread_attr_t *attr, void *(*start)(void *),
                     void *arg); /* bionic_pthread.c */

#define LIB_DIR "/data/app/" DCR_PKG_NAME "-1/lib/arm"
#define PROXY_MAGIC 0x50524F58u /* 'PROX' */
#define MAX_IFACES 8

extern so_module main_mod, unity_mod, mono_mod;

/* ================================ proxies ================================= */
enum { PROXY_JNIBRIDGE, PROXY_CSHARP };

typedef struct {
  uint32_t magic;
  int kind;
  RMutex lock;           /* JNIBridge$a's monitor: reentrant, as in Java */
  jlong ptr;             /* JNIBridge: the native proxy; 0 once disabled */
  jlong handle;          /* C#: the AndroidJavaProxy's GC handle (a long in Unity 6) */
  int n;
  JClass *ifaces[MAX_IFACES];
} Proxy;

static void proxy_finalize(JObj *o) {
  free(o->p);
  o->p = NULL;
}

int jni_is_proxy(const JObj *o) {
  return o && o->finalize == proxy_finalize && o->p && ((const Proxy *)o->p)->magic == PROXY_MAGIC;
}

/* A java.lang.reflect.Proxy for `ifaces` (a Class or a Class[]). */
static JObj *new_proxy(int kind, jlong ptr, jlong handle, const JObj *ifaces) {
  Proxy *p = calloc(1, sizeof *p);
  p->magic = PROXY_MAGIC;
  p->kind = kind;
  rmutexInit(&p->lock);
  p->ptr = ptr;
  p->handle = handle;
  if (ifaces && ifaces->kind == JK_CLASS) {
    p->ifaces[p->n++] = ifaces->c.of;
  } else if (ifaces && ifaces->kind == JK_ARRAY && ifaces->a.elem == 'L') {
    for (jsize i = 0; i < ifaces->a.len && p->n < MAX_IFACES; i++) {
      const JObj *c = ((JObj **)ifaces->a.data)[i];
      if (c && c->kind == JK_CLASS)
        p->ifaces[p->n++] = c->c.of;
    }
  }
  if (!p->n)
    p->ifaces[p->n++] = jni_class("java/lang/Object");
  JObj *o = jni_new(p->ifaces[0]->name); /* instanceof its first interface */
  o->p = p;
  o->finalize = proxy_finalize;
  static int logged;
  if (logged < 32 && ++logged)
    debugPrintf("[proxy] new %s%s (%s %p)%s\n", p->ifaces[0]->name, p->n > 1 ? " +" : "",
                kind == PROXY_CSHARP ? "C# handle" : "native", kind == PROXY_CSHARP
                ? (void *)(uintptr_t)handle : (void *)(uintptr_t)ptr,
                logged == 32 ? " -- not logging further proxies" : "");
  return o;
}

/* JNIBridge.newInterfaceProxy(J[Ljava/lang/Class;)Ljava/lang/Object; */
jvalue jni_h_newInterfaceProxy(JObj *self, const jvalue *a, const JMethod *m) {
  return jv_l(new_proxy(PROXY_JNIBRIDGE, a[0].j, 0, a[1].l));
}

/* JNIBridge.disableInterfaceProxy(Ljava/lang/Object;)V */
jvalue jni_h_disableInterfaceProxy(JObj *self, const jvalue *a, const JMethod *m) {
  JObj *o = a[0].l;
  if (jni_is_proxy(o)) {
    Proxy *p = o->p;
    rmutexLock(&p->lock);
    p->ptr = 0;
    rmutexUnlock(&p->lock);
  }
  return jv_none();
}

static JObj *box(char t, jvalue v) {
  const char *cls = t == 'Z' ? "java/lang/Boolean" : t == 'B' ? "java/lang/Byte"
                  : t == 'C' ? "java/lang/Character" : t == 'S' ? "java/lang/Short"
                  : t == 'I' ? "java/lang/Integer" : t == 'J' ? "java/lang/Long"
                  : t == 'F' ? "java/lang/Float" : "java/lang/Double";
  JObj *o = jni_new(cls);
  switch (t) {
  case 'Z': o->v[0] = v.z; break;
  case 'B': o->v[0] = v.b; break;
  case 'C': o->v[0] = v.c; break;
  case 'S': o->v[0] = v.s; break;
  case 'I': o->v[0] = v.i; break;
  case 'J': memcpy(&o->v[0], &v.j, 8); break;
  case 'F': memcpy(&o->v[0], &v.f, 4); break;
  default: memcpy(&o->v[0], &v.d, 8); break;
  }
  return o;
}

static jvalue unbox(const JObj *o, char t) {
  jvalue r;
  r.j = 0;
  if (t == 'L' || t == '[') {
    r.l = (void *)o;
    return r;
  }
  if (!o || o->kind != JK_OBJECT)
    return r; /* a null for a primitive: a phone would throw; 0 is the kind answer */
  int wide = jni_is(o, "java/lang/Long") || jni_is(o, "java/lang/Double");
  int fl = jni_is(o, "java/lang/Float"), db = jni_is(o, "java/lang/Double");
  switch (t) {
  case 'J': if (wide && !db) memcpy(&r.j, &o->v[0], 8); else r.j = (jlong)o->v[0]; break;
  case 'F': if (fl) memcpy(&r.f, &o->v[0], 4); else r.f = (jfloat)o->v[0]; break;
  case 'D':
    if (db) memcpy(&r.d, &o->v[0], 8);
    else if (fl) { float f; memcpy(&f, &o->v[0], 4); r.d = f; }
    else r.d = (jdouble)o->v[0];
    break;
  default: r.i = (jint)o->v[0]; break;
  }
  return r;
}

/* Called by jni_core's invoke() for every instance method called on a proxy.
 * JNIBridge proxies go to native JNIBridge.invoke(ptr, declaringClass, Method,
 * args); C# AndroidJavaProxy ones (ReflectionHelper$1.invoke) to native
 * ReflectionHelper.nativeProxyInvoke(handle, method.getName(), args). */
jvalue jni_proxy_call(JObj *self, JMethod *m, const jvalue *args) {
  typedef void *(*invoke_fn)(void *env, void *cls, jlong ptr, void *decl, void *method, void *argv);
  typedef void *(*cs_invoke_fn)(void *env, void *cls, jlong handle, void *name, void *argv);
  static invoke_fn native;
  static cs_invoke_fn cs_native;
  Proxy *p = self->p;
  if (!native)
    native = (invoke_fn)jni_native("bitter/jnibridge/JNIBridge", "invoke");
  if (!cs_native)
    cs_native = (cs_invoke_fn)jni_native("com/unity3d/player/ReflectionHelper", "nativeProxyInvoke");

  /* Declaring class: one of the proxy's interfaces (java.lang.Object for
   * equals/hashCode/toString, as java.lang.reflect.Proxy does). */
  JClass *decl = NULL;
  for (int i = 0; i < p->n && !decl; i++)
    if (p->ifaces[i] == m->cls)
      decl = m->cls;
  if (!decl)
    decl = (!strcmp(m->name, "equals") || !strcmp(m->name, "hashCode") || !strcmp(m->name, "toString"))
               ? jni_class("java/lang/Object") : p->ifaces[0];
  JMethod *im = decl == m->cls ? m : jni_method(decl, m->name, m->sig, 0);

  /* Arguments as Object[] (null when the method takes none), boxed. */
  int n = 0;
  char types[24];
  for (const char *s = m->sig[0] == '(' ? m->sig + 1 : ""; *s && *s != ')' && n < 24; n++) {
    types[n] = *s;
    while (*s == '[')
      s++;
    s = *s == 'L' ? strchr(s, ';') + 1 : s + 1;
  }
  JObj *argv = NULL;
  if (n) {
    argv = jni_array('L', n);
    for (int i = 0; i < n; i++) {
      char t = types[i];
      JObj *v = (t == 'L' || t == '[') ? jni_retain(args[i].l) : box(t, args[i]);
      ((JObj **)argv->a.data)[i] = v;
    }
  }
  JObj *mobj = jni_new("java/lang/reflect/Method");
  mobj->p = im;

  jvalue r;
  r.j = 0;
  rmutexLock(&p->lock);
  JObj *ret = NULL;
  if (p->kind == PROXY_CSHARP && cs_native) {
    JObj *name = jni_str(m->name);
    ret = cs_native(g_jni_env, jni_class("com/unity3d/player/ReflectionHelper")->obj, p->handle,
                    name, argv);
    jni_release(name);
  } else if (p->kind == PROXY_JNIBRIDGE && p->ptr && native) {
    ret = native(g_jni_env, jni_class("bitter/jnibridge/JNIBridge")->obj, p->ptr, decl->obj, mobj,
                 argv);
  } else if (p->kind == PROXY_CSHARP ? !cs_native : !native) {
    debugPrintf("[proxy] %s.%s called but its native invoke is not registered\n", decl->name,
                m->name);
  }
  r = unbox(ret, m->ret);
  if (m->ret != 'L' && m->ret != '[' && ret)
    jni_release(ret);
  rmutexUnlock(&p->lock);
  jni_release(mobj);
  jni_release(argv);
  return r;
}

/* ======================= java.lang.reflect.Method ========================= */
static const JMethod *meth_of(const JObj *self) {
  const JMethod *jm = self ? self->p : NULL;
  return jm && jm->magic == JMETH_MAGIC ? jm : NULL;
}

/* The Class for one type in a signature: primitives by their Java names. */
static JObj *type_class(const char *s, const char **end) {
  const char *e = s;
  while (*e == '[')
    e++;
  e = *e == 'L' ? strchr(e, ';') + 1 : e + 1;
  if (end)
    *end = e;
  char name[112];
  size_t len = (size_t)(e - s) < sizeof name ? (size_t)(e - s) : sizeof name - 1;
  if (s[0] == 'L') {
    snprintf(name, sizeof name, "%.*s", (int)(len - 2), s + 1);
  } else if (s[0] == '[') {
    snprintf(name, sizeof name, "%.*s", (int)len, s);
  } else {
    static const char *const prim[] = {"Zboolean", "Bbyte", "Cchar", "Sshort", "Iint",
                                       "Jlong", "Ffloat", "Ddouble", "Vvoid", NULL};
    snprintf(name, sizeof name, "void");
    for (int i = 0; prim[i]; i++)
      if (prim[i][0] == s[0])
        snprintf(name, sizeof name, "%s", prim[i] + 1);
  }
  return jni_class(name)->obj;
}

jvalue jni_h_method_getName(JObj *self, const jvalue *a, const JMethod *m) {
  const JMethod *jm = meth_of(self);
  return jv_l(jni_str(jm ? jm->name : ""));
}
jvalue jni_h_method_getDeclaringClass(JObj *self, const jvalue *a, const JMethod *m) {
  const JMethod *jm = meth_of(self);
  return jv_l(jm ? jm->cls->obj : NULL);
}
jvalue jni_h_method_getReturnType(JObj *self, const jvalue *a, const JMethod *m) {
  const JMethod *jm = meth_of(self);
  const char *r = jm ? strchr(jm->sig, ')') : NULL;
  return jv_l(r ? type_class(r + 1, NULL) : NULL);
}
jvalue jni_h_method_getParameterTypes(JObj *self, const jvalue *a, const JMethod *m) {
  const JMethod *jm = meth_of(self);
  const char *s = jm && jm->sig[0] == '(' ? jm->sig + 1 : "";
  JObj *tmp[24];
  int n = 0;
  while (*s && *s != ')' && n < 24)
    tmp[n++] = type_class(s, &s);
  JObj *arr = jni_array('L', n);
  for (int i = 0; i < n; i++)
    ((JObj **)arr->a.data)[i] = jni_retain(tmp[i]);
  return jv_l(arr);
}
jvalue jni_h_method_getModifiers(JObj *self, const jvalue *a, const JMethod *m) {
  const JMethod *jm = meth_of(self);
  return jv_i(jm && jm->is_static ? 0x9 : 0x1); /* public (static) */
}
jvalue jni_h_method_equals(JObj *self, const jvalue *a, const JMethod *m) {
  const JObj *o = a[0].l;
  return jv_z(o && o->kind == JK_OBJECT && jni_is(o, "java/lang/reflect/Method") && o->p == self->p);
}
jvalue jni_h_method_hashCode(JObj *self, const jvalue *a, const JMethod *m) {
  return jv_i((jint)(uintptr_t)self->p);
}
jvalue jni_h_method_toString(JObj *self, const jvalue *a, const JMethod *m) {
  const JMethod *jm = meth_of(self);
  return jv_l(jm ? jni_str_fmt("%s.%s%s", jm->cls->name, jm->name, jm->sig) : jni_str(""));
}

/* ====================== com.unity3d.player.ReflectionHelper ================
 * Unity's C# AndroidJavaObject / AndroidJavaClass / AndroidJavaProxy do every
 * Java lookup through these (in the APK). Java picks the best-matching member
 * for a signature C# builds from its own argument types; here the member is
 * the interned JNI method/field (jni_method_best), the same object JNI
 * GetMethodID/GetFieldID return, so FromReflectedMethod/Field give an ID the
 * handler tables understand. */
jvalue jni_h_rh_getMethodID(JObj *self, const jvalue *a, const JMethod *m) {
  JClass *c = jni_class_of(a[0].l);
  if (!c) {
    jni_throw("java/lang/NullPointerException", "ReflectionHelper.getMethodID: no class");
    return jv_l(NULL);
  }
  JObj *o = jni_new("java/lang/reflect/Method");
  o->p = jni_method_best(c, jni_utf(a[1].l), jni_utf(a[2].l), a[3].z);
  return jv_l(o);
}
jvalue jni_h_rh_getConstructorID(JObj *self, const jvalue *a, const JMethod *m) {
  JClass *c = jni_class_of(a[0].l);
  if (!c) {
    jni_throw("java/lang/NullPointerException", "ReflectionHelper.getConstructorID: no class");
    return jv_l(NULL);
  }
  JObj *o = jni_new("java/lang/reflect/Constructor");
  o->p = jni_method_best(c, "<init>", jni_utf(a[1].l), 0);
  return jv_l(o);
}
jvalue jni_h_rh_getFieldID(JObj *self, const jvalue *a, const JMethod *m) {
  JClass *c = jni_class_of(a[0].l);
  if (!c) {
    jni_throw("java/lang/NullPointerException", "ReflectionHelper.getFieldID: no class");
    return jv_l(NULL);
  }
  JObj *o = jni_new("java/lang/reflect/Field");
  o->p = jni_field(c, jni_utf(a[1].l), jni_utf(a[2].l), a[3].z);
  return jv_l(o);
}
/* newProxyInstance(ILjava/lang/Class;) and (I[Ljava/lang/Class;) */
jvalue jni_h_rh_newProxyInstance(JObj *self, const jvalue *a, const JMethod *m) {
  return jv_l(new_proxy(PROXY_CSHARP, 0, a[0].j, a[1].l));
}

/* ======================== ClassLoader.findLibrary ========================= */
/* Where the app's lib<name>.so lives, or null (as Android answers for one it
 * does not have). Only the libraries this wrapper loads resolve: dlopen
 * (bionic_dl.c) matches these paths by file name. Unity loads Mono this way:
 * findLibrary("mono") then dlopen(path); without it, "Failed to load Mono."  */
jvalue jni_h_findLibrary(JObj *self, const jvalue *a, const JMethod *m) {
  const char *name = jni_utf(a[0].l);
  const so_module *mod = !strcmp(name, "mono") ? &mono_mod : !strcmp(name, "unity") ? &unity_mod
                       : !strcmp(name, "main") ? &main_mod : NULL;
  if (!mod || !mod->load_virtbase) {
    debugPrintf("[jni] ClassLoader.findLibrary(%s) -> null (not part of this port)\n", name);
    return jv_l(NULL);
  }
  JObj *path = jni_str_fmt(LIB_DIR "/lib%s.so", name);
  debugPrintf("[jni] ClassLoader.findLibrary(%s) -> %s\n", name, jni_utf(path));
  return jv_l(path);
}

/* ================================ loopers ================================= */
typedef struct Post {
  JObj *r;               /* a Runnable, a Message or a frame callback's post */
  u64 when;              /* system tick */
  struct Post *next;
} Post;

typedef struct {
  Mutex m;
  CondVar cv;
  Post *head;
  volatile int tid;      /* the thread that drains it; 0 until known */
  void *volatile ndk;    /* its native ALooper; NULL for the frame-loop thread */
  JObj *looper;          /* its android.os.Looper; NULL for the UI thread's, the main one */
} Queue;

/* The UI thread, the frame-loop thread, then the HandlerThreads. */
enum { LOOPER_UI = 0, LOOPER_ENGINE = 1, LOOPER_THREADS = 2, LOOPER_MAX = 10 };
static Queue g_q[LOOPER_MAX];
static int g_ui_started;
static Mutex g_start_lock;

#define C_FRAME_POST "android/view/Choreographer$PortFramePost"
#define FRAME_MS 16

void *b_ALooper_prepare(int opts);                                       /* android_ndk.c */
int b_ALooper_pollOnce(int timeout_ms, int *fd, int *events, void **data);
void b_ALooper_wake(void *l);
/* A call the frame-loop thread hands over and waits for. */
static void (*volatile g_ui_call)(void *);
static void *g_ui_call_arg;

static void run_runnable(JObj *r) {
  static JMethod *run;
  if (!run)
    run = jni_method(jni_class("java/lang/Runnable"), "run", "()V", 0);
  jni_call(r, run, NULL);
  jni_exception_report("Runnable.run");
}

/* What Handler.dispatchMessage does: the Message's Runnable, or the Handler's Callback. */
static void run_message(JObj *msg) {
  JObj *runnable = jni_get_field(msg, "callback").l;
  if (runnable) {
    run_runnable(runnable);
    return;
  }
  JObj *h = jni_get_field(msg, "target").l;
  JObj *cb = h ? h->p : NULL;
  if (!cb)
    return;
  static JMethod *handle;
  if (!handle)
    handle = jni_method(jni_class("android/os/Handler$Callback"), "handleMessage", "(Landroid/os/Message;)Z", 0);
  jvalue args[1];
  args[0] = jv_l(msg);
  jni_call(cb, handle, args);
  jni_exception_report("Handler$Callback.handleMessage");
}

static void run_frame(JObj *post) {
  static JMethod *do_frame;
  if (!do_frame)
    do_frame = jni_method(jni_class("android/view/Choreographer$FrameCallback"), "doFrame", "(J)V", 0);
  jvalue args[1];
  args[0] = jv_j((jlong)dcr_monotonic_ns());
  jni_call(post->p, do_frame, args);
  jni_exception_report("Choreographer$FrameCallback.doFrame");
}

static void run_post(JObj *r) {
  if (jni_is(r, "android/os/Message"))
    run_message(r);
  else if (jni_is(r, C_FRAME_POST))
    run_frame(r);
  else
    run_runnable(r);
}

static void enqueue(int q, JObj *r, u64 delay_ms) {
  Post *p = calloc(1, sizeof *p);
  p->r = jni_retain(r);
  p->when = armGetSystemTick() + armNsToTicks(delay_ms * 1000000ull);
  mutexLock(&g_q[q].m);
  Post **pp = &g_q[q].head;
  while (*pp && (*pp)->when <= p->when)
    pp = &(*pp)->next;
  p->next = *pp;
  *pp = p;
  condvarWakeAll(&g_q[q].cv);
  mutexUnlock(&g_q[q].m);
  if (g_q[q].ndk)
    b_ALooper_wake(g_q[q].ndk);
}

/* Pop the first post that is due; with `wait`, block until one is. */
static JObj *dequeue(int q, int wait) {
  Queue *Q = &g_q[q];
  JObj *r = NULL;
  mutexLock(&Q->m);
  for (;;) {
    u64 now = armGetSystemTick();
    if (Q->head && Q->head->when <= now) {
      Post *p = Q->head;
      Q->head = p->next;
      r = p->r;
      free(p);
      break;
    }
    if (!wait)
      break;
    if (Q->head)
      condvarWaitTimeout(&Q->cv, &Q->m, armTicksToNs(Q->head->when - now));
    else
      condvarWait(&Q->cv, &Q->m);
  }
  mutexUnlock(&Q->m);
  return r;
}

/* How long a looper thread may sleep: until its next delayed post; -1, for ever. */
static int sleep_ms(int q) {
  Queue *Q = &g_q[q];
  int ms = -1;
  mutexLock(&Q->m);
  if (Q->head) {
    u64 now = armGetSystemTick();
    ms = Q->head->when <= now ? 0 : (int)(armTicksToNs(Q->head->when - now) / 1000000ull) + 1;
  }
  mutexUnlock(&Q->m);
  return ms;
}

/* A thread with a looper: what is posted to its Java queue, and its native one. */
static void *looper_thread(void *arg) {
  const int q = (int)(intptr_t)arg;
  g_q[q].tid = b_gettid();
  debugPrintf("[looper] %s thread running (tid %d)\n", q == LOOPER_UI ? "UI" : "a HandlerThread's", g_q[q].tid);
  g_q[q].ndk = b_ALooper_prepare(0);
  for (;;) {
    JObj *r;
    while ((r = dequeue(q, 0))) {
      run_post(r);
      jni_release(r);
    }
    if (q == LOOPER_UI && g_ui_call) {
      g_ui_call(g_ui_call_arg);
      __atomic_store_n(&g_ui_call, NULL, __ATOMIC_RELEASE);
    }
    int ms = sleep_ms(q);
    if (ms != 0)
      b_ALooper_pollOnce(ms, NULL, NULL, NULL);
  }
  return NULL;
}

static void ensure_ui_thread(void) {
  if (g_ui_started)
    return;
  mutexLock(&g_start_lock);
  if (!g_ui_started) {
    /* The engine's JNI_OnLoad and initJni run on it: a main thread's stack. */
    b_pthread_attr_t attr = {.stack_size = 8u * 1024 * 1024};
    b_pthread_t t;
    if (b_pthread_create(&t, &attr, looper_thread, (void *)(intptr_t)LOOPER_UI) == 0)
      g_ui_started = 1;
    else
      debugPrintf("[looper] could not start the UI thread\n");
  }
  mutexUnlock(&g_start_lock);
}

void jni_looper_call_on_ui(void (*fn)(void *), void *arg) {
  ensure_ui_thread();
  while (!g_q[LOOPER_UI].ndk)
    svcSleepThread(1000000ll);
  g_ui_call_arg = arg;
  __atomic_store_n(&g_ui_call, fn, __ATOMIC_RELEASE);
  b_ALooper_wake(g_q[LOOPER_UI].ndk);
  while (__atomic_load_n(&g_ui_call, __ATOMIC_ACQUIRE))
    svcSleepThread(1000000ll);
}

/* The frame-loop thread: its looper, and the posts due to it. */
void jni_looper_bind_engine(void) {
  g_q[LOOPER_ENGINE].tid = b_gettid();
  if (!g_q[LOOPER_ENGINE].looper) {
    g_q[LOOPER_ENGINE].looper = jni_new("android/os/Looper");
    g_q[LOOPER_ENGINE].looper->immortal = 1;
    g_q[LOOPER_ENGINE].looper->v[0] = LOOPER_ENGINE + 1;
  }
}

int jni_looper_on_engine(void) { return b_gettid() == g_q[LOOPER_ENGINE].tid; }

void jni_looper_run_engine(void) {
  JObj *r;
  for (int budget = 64; budget-- && (r = dequeue(LOOPER_ENGINE, 0));) {
    run_post(r);
    jni_release(r);
  }
}

static int looper_of(const JObj *looper) { return looper && looper->v[0] ? (int)looper->v[0] - 1 : LOOPER_UI; }

/* The calling thread's queue; the UI thread's for one without a looper: a phone
 * would give null, but nothing here can run a loop on those. */
static int my_queue(void) {
  int tid = b_gettid();
  for (int q = LOOPER_ENGINE; q < LOOPER_MAX; q++)
    if (g_q[q].looper && tid == g_q[q].tid)
      return q;
  return LOOPER_UI;
}

static JObj *looper_object(int q) { return g_q[q].looper ? g_q[q].looper : jni_singleton("android/os/Looper"); }

jvalue jni_h_getMainLooper(JObj *self, const jvalue *a, const JMethod *m) {
  return jv_l(jni_singleton("android/os/Looper"));
}
jvalue jni_h_myLooper(JObj *self, const jvalue *a, const JMethod *m) { return jv_l(looper_object(my_queue())); }

/* Activity.runOnUiThread(Runnable) */
jvalue jni_h_runOnUiThread(JObj *self, const jvalue *a, const JMethod *m) {
  JObj *r = a[0].l;
  if (!r)
    return jv_none();
  if (g_ui_started && b_gettid() == g_q[LOOPER_UI].tid) {
    run_runnable(r);
  } else {
    ensure_ui_thread();
    enqueue(LOOPER_UI, r, 0);
  }
  return jv_none();
}

/* Handler(...): v[0] = 1 + the looper it posts to, p = its Callback. Handler()
 * and Handler(Callback) bind to the calling thread's looper. */
static void free_handler(JObj *o) {
  jni_release(o->p);
  o->p = NULL;
}
jvalue jni_h_handler_init(JObj *self, const jvalue *a, const JMethod *m) {
  const int has_looper = !strncmp(m->sig, "(Landroid/os/Looper;", 20);
  JObj *looper = has_looper ? a[0].l : looper_object(my_queue());
  self->v[0] = 1 + looper_of(looper);
  if (strstr(m->sig, "Handler$Callback;") && a[has_looper ? 1 : 0].l) {
    self->p = jni_retain(a[has_looper ? 1 : 0].l);
    self->finalize = free_handler;
  }
  return jv_none();
}
static int handler_queue(const JObj *h) { return h && h->v[0] ? (int)h->v[0] - 1 : LOOPER_UI; }
static jvalue handler_post(JObj *self, JObj *r, u64 delay_ms) {
  if (!r)
    return jv_z(0);
  int q = handler_queue(self);
  if (q == LOOPER_UI)
    ensure_ui_thread();
  enqueue(q, r, delay_ms);
  return jv_z(1);
}
jvalue jni_h_handler_post(JObj *self, const jvalue *a, const JMethod *m) {
  return handler_post(self, a[0].l, 0);
}
jvalue jni_h_handler_postDelayed(JObj *self, const jvalue *a, const JMethod *m) {
  /* postDelayed(Runnable, long) and postDelayed(Runnable, Object token, long) */
  jlong ms = !strcmp(m->sig, "(Ljava/lang/Runnable;J)Z") ? a[1].j : a[2].j;
  return handler_post(self, a[0].l, ms > 0 ? (u64)ms : 0);
}

/* Takes out of queue q the posts `match` says yes to; `what`: its second argument. */
typedef int (*PostMatch)(const JObj *post, const void *what);
static void drop_posts(int q, PostMatch match, const void *what) {
  JObj *drop[16];
  int nd = 0;
  mutexLock(&g_q[q].m);
  for (Post **pp = &g_q[q].head; *pp;) {
    if (nd < 16 && match((*pp)->r, what)) {
      Post *p = *pp;
      *pp = p->next;
      drop[nd++] = p->r;
      free(p);
    } else {
      pp = &(*pp)->next;
    }
  }
  mutexUnlock(&g_q[q].m);
  for (int i = 0; i < nd; i++)
    jni_release(drop[i]);
}
static int is_this_post(const JObj *post, const void *r) { return post == r; }
jvalue jni_h_handler_removeCallbacks(JObj *self, const jvalue *a, const JMethod *m) {
  drop_posts(handler_queue(self), is_this_post, a[0].l);
  return jv_none();
}
jvalue jni_h_handler_getLooper(JObj *self, const jvalue *a, const JMethod *m) {
  return jv_l(looper_object(handler_queue(self)));
}

/* ------------------------------------------------------------- Message */
/* The arguments after the Handler, by signature: what, arg1, arg2, then an Object
 * or a Runnable (Handler.obtainMessage and Message.obtain, every form of them). */
static JObj *new_message(JObj *target, const jvalue *a, const char *s) {
  JObj *msg = jni_new("android/os/Message");
  if (target)
    jni_set_field(msg, "target", jv_l(target), 1);
  int ints = 0;
  while (*s && *s != ')') {
    if (*s == 'I') {
      jni_set_field(msg, ints == 0 ? "what" : ints == 1 ? "arg1" : "arg2", jv_i(a->i), 0);
      ints++;
      s++;
    } else if (*s == 'L') {
      if (a->l)
        jni_set_field(msg, !strncmp(s, "Ljava/lang/Runnable;", 20) ? "callback" : "obj", jv_l(a->l), 1);
      s = strchr(s, ';') + 1;
    } else {
      break;
    }
    a++;
  }
  return msg;
}
jvalue jni_h_handler_obtainMessage(JObj *self, const jvalue *a, const JMethod *m) {
  return jv_l(new_message(self, a, m->sig + 1));
}
jvalue jni_h_message_obtain(JObj *self, const jvalue *a, const JMethod *m) {
  static const char k_handler[] = "(Landroid/os/Handler;";
  const size_t n = sizeof k_handler - 1;
  if (!strncmp(m->sig, k_handler, n))
    return jv_l(new_message(a[0].l, a + 1, m->sig + n));
  return jv_l(new_message(NULL, a, m->sig + 1));
}
jvalue jni_h_message_sendToTarget(JObj *self, const jvalue *a, const JMethod *m) {
  handler_post(jni_get_field(self, "target").l, self, 0);
  return jv_none();
}
jvalue jni_h_message_getTarget(JObj *self, const jvalue *a, const JMethod *m) {
  return jv_l(jni_retain(jni_get_field(self, "target").l));
}
jvalue jni_h_handler_sendMessage(JObj *self, const jvalue *a, const JMethod *m) {
  /* sendMessage(Message) and sendMessageDelayed(Message, long) */
  jni_set_field(a[0].l, "target", jv_l(self), 1);
  const jlong ms = !strcmp(m->name, "sendMessageDelayed") ? a[1].j : 0;
  return handler_post(self, a[0].l, ms > 0 ? (u64)ms : 0);
}
jvalue jni_h_handler_sendEmptyMessage(JObj *self, const jvalue *a, const JMethod *m) {
  /* sendEmptyMessage(int) and sendEmptyMessageDelayed(int, long) */
  JObj *msg = jni_new("android/os/Message");
  jni_set_field(msg, "target", jv_l(self), 1);
  jni_set_field(msg, "what", jv_i(a[0].i), 0);
  const jlong ms = !strcmp(m->name, "sendEmptyMessageDelayed") ? a[1].j : 0;
  jvalue r = handler_post(self, msg, ms > 0 ? (u64)ms : 0);
  jni_release(msg);
  return r;
}
static int is_message_what(const JObj *post, const void *what) {
  return jni_is(post, "android/os/Message") && jni_get_field((JObj *)post, "what").i == *(const jint *)what;
}
jvalue jni_h_handler_removeMessages(JObj *self, const jvalue *a, const JMethod *m) {
  drop_posts(handler_queue(self), is_message_what, &a[0].i);
  return jv_none();
}
static int is_of_handler(const JObj *post, const void *handler) {
  return jni_is(post, "android/os/Message") && jni_get_field((JObj *)post, "target").l == handler;
}
jvalue jni_h_handler_removeAll(JObj *self, const jvalue *a, const JMethod *m) {
  drop_posts(handler_queue(self), is_of_handler, self);
  return jv_none();
}

/* ------------------------------------------------------- HandlerThread */
/* v[0] = 1 + its queue. The thread starts with Thread.start(); its Looper is there
 * from the first, so getLooper() has nothing to wait for. */
jvalue jni_h_ht_init(JObj *self, const jvalue *a, const JMethod *m) {
  static volatile int next = LOOPER_THREADS;
  const int q = __atomic_fetch_add(&next, 1, __ATOMIC_RELAXED);
  if (q >= LOOPER_MAX) {
    debugPrintf("[looper] too many HandlerThreads: %s shares the UI thread's queue\n", jni_utf(a[0].l));
    self->v[0] = LOOPER_UI + 1;
    return jv_none();
  }
  JObj *looper = jni_new("android/os/Looper");
  looper->immortal = 1;
  looper->v[0] = q + 1;
  g_q[q].looper = looper;
  self->v[0] = q + 1;
  debugPrintf("[looper] new HandlerThread(%s)\n", jni_utf(a[0].l));
  return jv_none();
}
jvalue jni_h_ht_getLooper(JObj *self, const jvalue *a, const JMethod *m) {
  return jv_l(looper_object(handler_queue(self)));
}
jvalue jni_h_thread_start(JObj *self, const jvalue *a, const JMethod *m) {
  const int q = jni_is(self, "android/os/HandlerThread") ? handler_queue(self) : LOOPER_UI;
  if (q < LOOPER_THREADS) {
    debugPrintf("[looper] Thread.start() of a %s: nothing to run\n", self ? self->cls->name : "null");
    return jv_none();
  }
  b_pthread_attr_t attr = {.stack_size = 1024u * 1024};
  b_pthread_t t;
  if (b_pthread_create(&t, &attr, looper_thread, (void *)(intptr_t)q) != 0)
    debugPrintf("[looper] could not start a HandlerThread\n");
  return jv_none();
}

/* -------------------------------------------------------- Choreographer */
static void free_frame_post(JObj *o) {
  jni_release(o->p);
  o->p = NULL;
}
jvalue jni_h_choreo_post(JObj *self, const jvalue *a, const JMethod *m) {
  if (!a[0].l)
    return jv_none();
  JObj *post = jni_new(C_FRAME_POST);
  post->p = jni_retain(a[0].l);
  post->finalize = free_frame_post;
  const int q = my_queue();
  if (q == LOOPER_UI)
    ensure_ui_thread();
  enqueue(q, post, FRAME_MS);
  jni_release(post);
  return jv_none();
}
static int is_frame_of(const JObj *post, const void *cb) { return jni_is(post, C_FRAME_POST) && post->p == cb; }
jvalue jni_h_choreo_remove(JObj *self, const jvalue *a, const JMethod *m) {
  drop_posts(my_queue(), is_frame_of, a[0].l);
  return jv_none();
}

/* The runtime's JNI core asks here before its tables: an instance method
 * called on a java.lang.reflect.Proxy goes to the proxy's handler. */
int port_jni_invoke(JObj *self, JMethod *m, const jvalue *args, jvalue *out) {
  if (m->is_static || !jni_is_proxy(self))
    return 0;
  *out = jni_proxy_call(self, m, args);
  return 1;
}
