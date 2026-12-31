#include "com_modrinth_sandbox_Sandbox.h"
#include "../modrinth_sandbox.h"

#define JNI_METHOD(name) Java_com_modrinth_sandbox_Sandbox_##name
#define HANDLE(type, value) ((ModrinthSandbox##type *)(intptr_t)(value))

static void raise_error(JNIEnv *env, const char *type, const char *message) {
    if ((*env)->ExceptionCheck(env)) return;
    jclass cls = (*env)->FindClass(env, type);
    if (cls) (*env)->ThrowNew(env, cls, message);
}

static void sandbox_error(JNIEnv *env, jclass cls) {
    const char *message = NULL;
    size_t len = 0;
    modrinth_sandbox_get_last_error(&message, &len);
    if (!message || !len || len > INT32_MAX) {
        raise_error(env, "java/io/IOException", "Sandbox operation failed");
        return;
    }
    jbyteArray bytes = (*env)->NewByteArray(env, (jsize)len);
    if (!bytes) return;
    (*env)->SetByteArrayRegion(env, bytes, 0, (jsize)len, (const jbyte *)message);
    if ((*env)->ExceptionCheck(env)) return;
    jmethodID fail = (*env)->GetStaticMethodID(env, cls, "fail", "([B)V");
    if (fail) (*env)->CallStaticVoidMethod(env, cls, fail, bytes);
}

static bool copy_strings(JNIEnv *env, jobjectArray array, ModrinthSandboxStringSlice *out) {
    jsize count = (*env)->GetArrayLength(env, array);
    if (!count) return true;
    ModrinthSandboxString *items = calloc((size_t)count, sizeof(*items));
    if (!items) goto oom;
    out->ptr = items;
    for (jsize i = 0; i < count; ++i) {
        jbyteArray bytes = (*env)->GetObjectArrayElement(env, array, i);
        if (!bytes) {
            raise_error(env, "java/lang/NullPointerException", "Missing command string");
            return false;
        }
        jsize len = (*env)->GetArrayLength(env, bytes);
        char *data = malloc(len ? (size_t)len : 1);
        if (!data) goto oom;
        items[i].ptr = data;
        items[i].len = (size_t)len;
        out->len++;
        if (len) (*env)->GetByteArrayRegion(env, bytes, 0, len, (jbyte *)data);
        (*env)->DeleteLocalRef(env, bytes);
        if ((*env)->ExceptionCheck(env)) return false;
    }
    return true;
oom:
    raise_error(env, "java/lang/OutOfMemoryError", "Sandbox command");
    return false;
}

static void release_strings(ModrinthSandboxStringSlice slice) {
    for (size_t i = 0; i < slice.len; ++i) free((void *)slice.ptr[i].ptr);
    free((void *)slice.ptr);
}

JNIEXPORT jlong JNICALL JNI_METHOD(create)(JNIEnv *env, jclass cls, jboolean noop) {
    ModrinthSandboxEnv *sandbox = NULL;
    if (!(noop ? modrinth_sandbox_create_noop_env(&sandbox) : modrinth_sandbox_create_env(&sandbox)))
        sandbox_error(env, cls);
    return (jlong)(intptr_t)sandbox;
}

JNIEXPORT jlong JNICALL JNI_METHOD(launch)(JNIEnv *env, jclass cls, jlong handle,
        jobjectArray fields, jboolean network, jboolean jvm, jboolean die,
        jint input, jint output, jint error) {
    enum { META, ARGS, DIRS, RO, RW, PASS, KEYS, VALUES, CWD, COUNT };
    ModrinthSandboxStringSlice f[COUNT] = {0};
    ModrinthSandboxCommand *command = NULL;
    ModrinthSandboxChild *child = NULL;
    for (int i = 0; i < COUNT; ++i) {
        jobjectArray group = (*env)->GetObjectArrayElement(env, fields, i);
        if (!group) {
            raise_error(env, "java/lang/NullPointerException", "Missing command field");
            goto cleanup;
        }
        if (!copy_strings(env, group, &f[i])) goto cleanup;
        (*env)->DeleteLocalRef(env, group);
    }
    if (f[META].len != 3 || f[CWD].len > 1 || f[KEYS].len != f[VALUES].len) {
        raise_error(env, "java/lang/IllegalArgumentException", "Invalid command fields");
        goto cleanup;
    }
    ModrinthSandboxCommandView view = {
        .executable = f[META].ptr[0], .app_container_name = f[META].ptr[1],
        .app_container_description = f[META].ptr[2], .args = f[ARGS],
        .ensure_dirs_exist = f[DIRS], .read_only_paths = f[RO], .read_write_paths = f[RW],
        .passthrough_environment = f[PASS],
        .extra_environment = {f[KEYS].ptr, f[KEYS].len, f[VALUES].ptr, f[VALUES].len},
        .allow_network = network, .is_jvm = jvm, .die_with_parent = die,
        .child_stdin = input, .child_stdout = output, .child_stderr = error
    };
    if (f[CWD].len) {
        view.working_directory.ptr = f[CWD].ptr[0].ptr;
        view.working_directory.len = f[CWD].ptr[0].len;
    }
    if (!modrinth_sandbox_prepare_command(view, &command) ||
        !modrinth_sandbox_spawn(HANDLE(Env, handle), &command, &child)) sandbox_error(env, cls);
cleanup:
    if (command) modrinth_sandbox_command_free(command);
    for (int i = 0; i < COUNT; ++i) release_strings(f[i]);
    return (jlong)(intptr_t)child;
}

JNIEXPORT jlong JNICALL JNI_METHOD(id)(JNIEnv *env, jclass cls, jlong child) {
    uint32_t pid = 0;
    if (!modrinth_sandbox_child_id(HANDLE(Child, child), &pid)) sandbox_error(env, cls);
    return pid;
}

JNIEXPORT jboolean JNICALL JNI_METHOD(poll)(JNIEnv *env, jclass cls, jlong child, jintArray result) {
    ModrinthSandboxExitStatus status = {0};
    if (!modrinth_sandbox_child_try_wait(HANDLE(Child, child), &status)) {
        sandbox_error(env, cls);
        return JNI_FALSE;
    }
    if (!status.exited) return JNI_FALSE;
    jint values[] = {status.success, status.has_code, status.code};
    (*env)->SetIntArrayRegion(env, result, 0, 3, values);
    return JNI_TRUE;
}

JNIEXPORT void JNICALL JNI_METHOD(terminate)(JNIEnv *env, jclass cls, jlong child) {
    if (!modrinth_sandbox_child_kill(HANDLE(Child, child))) sandbox_error(env, cls);
}

JNIEXPORT jlong JNICALL JNI_METHOD(takeInput)(JNIEnv *env, jclass cls, jlong child) {
    ModrinthSandboxPipeWriter *writer = NULL;
    if (!modrinth_sandbox_child_take_stdin(HANDLE(Child, child), &writer)) sandbox_error(env, cls);
    return (jlong)(intptr_t)writer;
}

JNIEXPORT jlong JNICALL JNI_METHOD(takeOutput)(JNIEnv *env, jclass cls, jlong child, jboolean err) {
    ModrinthSandboxPipeReader *reader = NULL;
    bool ok = err ? modrinth_sandbox_child_take_stderr(HANDLE(Child, child), &reader)
                  : modrinth_sandbox_child_take_stdout(HANDLE(Child, child), &reader);
    if (!ok) sandbox_error(env, cls);
    return (jlong)(intptr_t)reader;
}

JNIEXPORT jint JNICALL JNI_METHOD(readPipe)(JNIEnv *env, jclass cls, jlong reader,
        jbyteArray bytes, jint off, jint len) {
    uint8_t buffer[8192];
    size_t n = 0, limit = (size_t)len < sizeof buffer ? (size_t)len : sizeof buffer;
    if (!modrinth_sandbox_pipe_reader_read(HANDLE(PipeReader, reader), buffer, limit, &n)) {
        sandbox_error(env, cls);
        return -1;
    }
    if (!n) return -1;
    (*env)->SetByteArrayRegion(env, bytes, off, (jsize)n, (const jbyte *)buffer);
    return (jint)n;
}

JNIEXPORT jint JNICALL JNI_METHOD(writePipe)(JNIEnv *env, jclass cls, jlong writer,
        jbyteArray bytes, jint off, jint len) {
    uint8_t buffer[8192];
    size_t n = 0, limit = (size_t)len < sizeof buffer ? (size_t)len : sizeof buffer;
    (*env)->GetByteArrayRegion(env, bytes, off, (jsize)limit, (jbyte *)buffer);
    if ((*env)->ExceptionCheck(env)) return 0;
    if (!modrinth_sandbox_pipe_writer_write(HANDLE(PipeWriter, writer), buffer, limit, &n))
        sandbox_error(env, cls);
    return (jint)n;
}

JNIEXPORT void JNICALL JNI_METHOD(flushPipe)(JNIEnv *env, jclass cls, jlong writer) {
    if (!modrinth_sandbox_pipe_writer_flush(HANDLE(PipeWriter, writer))) sandbox_error(env, cls);
}

JNIEXPORT void JNICALL JNI_METHOD(freeEnv)(JNIEnv *env, jclass cls, jlong value) {
    (void)env;
    (void)cls;
    modrinth_sandbox_env_free(HANDLE(Env, value));
}
JNIEXPORT void JNICALL JNI_METHOD(freeChild)(JNIEnv *env, jclass cls, jlong value) {
    (void)env;
    (void)cls;
    modrinth_sandbox_child_free(HANDLE(Child, value));
}
JNIEXPORT void JNICALL JNI_METHOD(freeReader)(JNIEnv *env, jclass cls, jlong value) {
    (void)env;
    (void)cls;
    modrinth_sandbox_pipe_reader_free(HANDLE(PipeReader, value));
}
JNIEXPORT void JNICALL JNI_METHOD(freeWriter)(JNIEnv *env, jclass cls, jlong value) {
    (void)env;
    (void)cls;
    modrinth_sandbox_pipe_writer_free(HANDLE(PipeWriter, value));
}
