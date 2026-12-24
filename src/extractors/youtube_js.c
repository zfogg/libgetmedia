#include "youtube_js.h"
#include <quickjs.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

extern const unsigned char gm_ejs_lib[], gm_ejs_core[];
extern const size_t gm_ejs_lib_size, gm_ejs_core_size;

typedef struct budget {
  uint64_t deadline;
} budget;

static int interrupt(JSContext *ctx, void *opaque) {
  (void)ctx;
  return uv_hrtime() >= ((budget *)opaque)->deadline;
}

static int run_script(JSContext *ctx, const char *code, size_t size) {
  JSValue value = JS_Eval(ctx, code, size, "builtin.js", JS_EVAL_TYPE_GLOBAL);
  int failed = JS_IsException(value);
  JS_FreeValue(ctx, value);
  return failed ? -1 : 0;
}

static int solve_on_worker(const char *player, size_t player_size,
                           const char *requests_json, char **result) {
  JSRuntime *rt = JS_NewRuntime();
  if (!rt)
    return -1;
  JS_SetMemoryLimit(rt, 256 * 1024 * 1024);
  JS_SetMaxStackSize(rt, 8 * 1024 * 1024);
  budget limit = {uv_hrtime() + UINT64_C(45000000000)};
  JS_SetInterruptHandler(rt, interrupt, &limit);
  JSContext *ctx = JS_NewContext(rt);
  if (!ctx) {
    JS_FreeRuntime(rt);
    return -1;
  }
  static const char bootstrap[] =
      "function require(n){const r=(lib?.lib??lib)[n];if(!r)throw new "
      "Error('missing library');return r;}if(typeof "
      "structuredClone!=='function'){globalThis.structuredClone=x=>JSON.parse("
      "JSON.stringify(x));}";
  int failed = run_script(ctx, (const char *)gm_ejs_lib, gm_ejs_lib_size) ||
               run_script(ctx, bootstrap, sizeof(bootstrap) - 1) ||
               run_script(ctx, (const char *)gm_ejs_core, gm_ejs_core_size);
  JSValue global = JS_UNDEFINED, module = JS_UNDEFINED, function = JS_UNDEFINED;
  JSValue input = JS_UNDEFINED, requests = JS_UNDEFINED, output = JS_UNDEFINED,
          json = JS_UNDEFINED;
  const char *text = NULL;
  if (failed)
    goto done;
  global = JS_GetGlobalObject(ctx);
  module = JS_GetPropertyStr(ctx, global, "jsc");
  function = JS_GetPropertyStr(ctx, module, "default");
  if (!JS_IsFunction(ctx, function))
    goto done;
  input = JS_NewObject(ctx);
  requests =
      JS_ParseJSON(ctx, requests_json, strlen(requests_json), "requests.json");
  if (JS_IsException(input) || JS_IsException(requests) ||
      !JS_IsArray(requests))
    goto done;
  if (JS_SetPropertyStr(ctx, input, "type", JS_NewString(ctx, "player")) < 0 ||
      JS_SetPropertyStr(ctx, input, "player",
                        JS_NewStringLen(ctx, player, player_size)) < 0 ||
      JS_SetPropertyStr(ctx, input, "output_preprocessed", JS_NewBool(ctx, 0)) <
          0)
    goto done;
  if (JS_SetPropertyStr(ctx, input, "requests", requests) < 0) {
    requests = JS_UNDEFINED;
    goto done;
  }
  requests = JS_UNDEFINED;
  output = JS_Call(ctx, function, JS_UNDEFINED, 1, &input);
  if (JS_IsException(output))
    goto done;
  json = JS_JSONStringify(ctx, output, JS_UNDEFINED, JS_UNDEFINED);
  if (JS_IsException(json))
    goto done;
  text = JS_ToCString(ctx, json);
  if (!text || strlen(text) > 128 * 1024)
    goto done;
  *result = malloc(strlen(text) + 1);
  if (*result)
    memcpy(*result, text, strlen(text) + 1);
done:
  if (text)
    JS_FreeCString(ctx, text);
  JS_FreeValue(ctx, json);
  JS_FreeValue(ctx, output);
  JS_FreeValue(ctx, requests);
  JS_FreeValue(ctx, input);
  JS_FreeValue(ctx, function);
  JS_FreeValue(ctx, module);
  JS_FreeValue(ctx, global);
  JS_FreeContext(ctx);
  JS_FreeRuntime(rt);
  return *result ? 0 : -1;
}

typedef struct solve_job {
  const char *player;
  size_t player_size;
  const char *requests;
  char *result;
  int status;
} solve_job;

static uv_once_t solver_once = UV_ONCE_INIT;
static uv_mutex_t solver_mutex;
static int solver_mutex_error;

static void init_solver_mutex(void) {
  solver_mutex_error = uv_mutex_init(&solver_mutex);
}

static void solve_worker(void *opaque) {
  solve_job *job = opaque;
  job->status = solve_on_worker(job->player, job->player_size, job->requests,
                                &job->result);
}

int gm_youtube_js_solve(const char *player, size_t player_size,
                        const char *requests_json, char **result) {
  if (!result)
    return -1;
  *result = NULL;
  if (!player || !requests_json || !player_size ||
      player_size > 8 * 1024 * 1024 || strlen(requests_json) > 64 * 1024)
    return -1;
  uv_once(&solver_once, init_solver_mutex);
  if (solver_mutex_error)
    return -1;
  uv_mutex_lock(&solver_mutex);
  solve_job job = {player, player_size, requests_json, NULL, -1};
  uv_thread_options_t options = {UV_THREAD_HAS_STACK_SIZE, 16 * 1024 * 1024};
  uv_thread_t worker;
  if (uv_thread_create_ex(&worker, &options, solve_worker, &job)) {
    uv_mutex_unlock(&solver_mutex);
    return -1;
  }
  if (uv_thread_join(&worker)) {
    uv_mutex_unlock(&solver_mutex);
    return -1;
  }
  uv_mutex_unlock(&solver_mutex);
  *result = job.result;
  return job.status;
}
