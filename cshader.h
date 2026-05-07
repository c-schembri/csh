#ifndef CSHADER_H
#define CSHADER_H

/*
   cshader.h - single-header C11 shader DSL compiler.

   Usage:
     #define CSHADER_IMPLEMENTATION
     #include "cshader.h"

   Override allocation before including the implementation with:
     #define CSHADER_MALLOC(size) custom_malloc(size)
     #define CSHADER_REALLOC(ptr, size) custom_realloc(ptr, size)
     #define CSHADER_FREE(ptr) custom_free(ptr)
*/

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CSHADER_API
#ifdef CSHADER_STATIC
#define CSHADER_API static
#else
#define CSHADER_API extern
#endif
#endif

typedef struct cshader_string {
  char *data;
  size_t size;
} cshader_string;

typedef enum cshader_target {
  CSHADER_TARGET_VULKAN_HLSL,
  CSHADER_TARGET_D3D12_HLSL,
  CSHADER_TARGET_METAL,
  CSHADER_TARGET_COUNT
} cshader_target;

typedef enum cshader_stage {
  CSHADER_STAGE_VERTEX,
  CSHADER_STAGE_FRAGMENT,
  CSHADER_STAGE_COMPUTE,
  CSHADER_STAGE_GEOMETRY,
  CSHADER_STAGE_HULL,
  CSHADER_STAGE_DOMAIN,
  CSHADER_STAGE_MESH,
  CSHADER_STAGE_TASK,
  CSHADER_STAGE_RAY_GENERATION,
  CSHADER_STAGE_RAY_MISS,
  CSHADER_STAGE_RAY_CLOSEST_HIT,
  CSHADER_STAGE_COUNT
} cshader_stage;

typedef struct cshader_result {
  int ok;
  cshader_string source;
  cshader_string reflection_json;
  cshader_string error_message;
} cshader_result;

#define CSHADER_STRING_ZERO ((cshader_string){0, 0})
#define CSHADER_STRING_LIT(text) ((cshader_string){(char *)(text), sizeof(text) - 1u})

CSHADER_API cshader_result cshader_compile(cshader_string source, cshader_target target);
CSHADER_API cshader_result cshader_compile_cstr(const char *source, cshader_target target);
CSHADER_API void cshader_result_free(cshader_result *result);
CSHADER_API const char *cshader_target_extension(cshader_target target);

#ifndef CSHADER_NO_STDIO
CSHADER_API cshader_result cshader_compile_file(const char *source_path, cshader_target target);
CSHADER_API int cshader_write_file(const char *path, cshader_string text);
#endif

#ifdef __cplusplus
}
#endif

#endif /* CSHADER_H */

#ifdef CSHADER_IMPLEMENTATION

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifndef CSHADER_ASSERT
#define CSHADER_ASSERT(x) assert(x)
#endif

#ifndef CSHADER_MALLOC
#define CSHADER_MALLOC(size) malloc(size)
#endif
#ifndef CSHADER_REALLOC
#define CSHADER_REALLOC(ptr, size) realloc((ptr), (size))
#endif
#ifndef CSHADER_FREE
#define CSHADER_FREE(ptr) free(ptr)
#endif

#define CSHADER_ARRAY_COUNT(a) ((uint32_t)(sizeof(a) / sizeof((a)[0])))
#define CSHADER_KB(n) ((size_t)(n) * 1024u)
#define CSHADER_MB(n) (CSHADER_KB(n) * 1024u)
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define CSHADER_ALIGNOF(type) _Alignof(type)
#else
#define CSHADER_ALIGNOF(type) sizeof(void *)
#endif

typedef struct csh_pool_chunk {
  struct csh_pool_chunk *next;
  size_t used;
  size_t capacity;
  unsigned char data[1];
} csh_pool_chunk;

typedef struct csh_pool {
  csh_pool_chunk *first;
  int failed;
} csh_pool;

static void csh_pool_init(csh_pool *pool) {
  CSHADER_ASSERT(pool);
  pool->first = 0;
  pool->failed = 0;
}

static void csh_pool_release(csh_pool *pool) {
  csh_pool_chunk *chunk;
  csh_pool_chunk *next;
  if (!pool) return;
  chunk = pool->first;
  while (chunk) {
    next = chunk->next;
    CSHADER_FREE(chunk);
    chunk = next;
  }
  pool->first = 0;
  pool->failed = 0;
}

static void *csh_pool_push(csh_pool *pool, size_t size, size_t align) {
  csh_pool_chunk *chunk;
  uintptr_t base;
  uintptr_t aligned;
  size_t new_used;
  size_t capacity;
  size_t total;
  void *result;
  CSHADER_ASSERT(pool);
  if (size == 0) size = 1;
  if (align == 0) align = sizeof(void *);
  chunk = pool->first;
  if (chunk) {
    base = (uintptr_t)(chunk->data + chunk->used);
    aligned = (base + (uintptr_t)align - 1u) & ~((uintptr_t)align - 1u);
    new_used = (size_t)(aligned - (uintptr_t)chunk->data) + size;
    if (new_used <= chunk->capacity) {
      chunk->used = new_used;
      result = (void *)aligned;
      memset(result, 0, size);
      return result;
    }
  }
  capacity = CSHADER_KB(64);
  if (capacity < size + align) capacity = size + align;
  total = sizeof(csh_pool_chunk) + capacity;
  chunk = (csh_pool_chunk *)CSHADER_MALLOC(total);
  if (!chunk) {
    pool->failed = 1;
    return 0;
  }
  chunk->next = pool->first;
  chunk->used = 0;
  chunk->capacity = capacity;
  pool->first = chunk;
  base = (uintptr_t)chunk->data;
  aligned = (base + (uintptr_t)align - 1u) & ~((uintptr_t)align - 1u);
  new_used = (size_t)(aligned - (uintptr_t)chunk->data) + size;
  chunk->used = new_used;
  result = (void *)aligned;
  memset(result, 0, size);
  return result;
}

static cshader_string csh_pool_copy_string(csh_pool *pool, cshader_string text) {
  cshader_string result = CSHADER_STRING_ZERO;
  char *data;
  CSHADER_ASSERT(pool);
  data = (char *)csh_pool_push(pool, text.size + 1u, CSHADER_ALIGNOF(char));
  if (!data) return result;
  if (text.size > 0 && text.data) memcpy(data, text.data, text.size);
  data[text.size] = '\0';
  result.data = data;
  result.size = text.size;
  return result;
}

static cshader_string csh_pool_copy_cstr(csh_pool *pool, const char *text) {
  cshader_string src;
  if (!text) return CSHADER_STRING_ZERO;
  src.data = (char *)text;
  src.size = strlen(text);
  return csh_pool_copy_string(pool, src);
}

static int csh_string_equal(cshader_string a, cshader_string b) {
  return a.size == b.size && (a.size == 0 || memcmp(a.data, b.data, a.size) == 0);
}

static cshader_string csh_heap_copy(cshader_string text) {
  cshader_string result = CSHADER_STRING_ZERO;
  char *data = (char *)CSHADER_MALLOC(text.size + 1u);
  if (!data) return result;
  if (text.size > 0 && text.data) memcpy(data, text.data, text.size);
  data[text.size] = '\0';
  result.data = data;
  result.size = text.size;
  return result;
}

static cshader_result csh_result_error_cstr(const char *message) {
  cshader_result result;
  memset(&result, 0, sizeof(result));
  result.error_message.data = (char *)CSHADER_MALLOC(strlen(message) + 1u);
  if (result.error_message.data) {
    result.error_message.size = strlen(message);
    memcpy(result.error_message.data, message, result.error_message.size + 1u);
  }
  return result;
}

#define CSHADER_MAX_ATTRS 16
#define CSHADER_MAX_RESOURCES 64
#define CSHADER_MAX_UNIFORMS 32
#define CSHADER_MAX_FIELDS 128
#define CSHADER_MAX_IO 32
#define CSHADER_MAX_FUNCTIONS 64
#define CSHADER_MAX_STAGES 32
#define CSHADER_MAX_PASSES 32

typedef struct csh_attr {
  cshader_string name;
  cshader_string args;
} csh_attr;

typedef struct csh_attr_list {
  csh_attr attrs[CSHADER_MAX_ATTRS];
  uint32_t count;
} csh_attr_list;

typedef struct csh_binding {
  cshader_string kind;
  int32_t index;
  int32_t space;
} csh_binding;

typedef struct csh_resource_decl {
  cshader_string type;
  cshader_string name;
  csh_binding bind;
} csh_resource_decl;

typedef struct csh_field_decl {
  cshader_string type;
  cshader_string name;
  cshader_string default_value;
  cshader_string label;
  cshader_string category;
  cshader_string unit;
  cshader_string ui;
  cshader_string semantic_name;
  int32_t semantic_index;
  int32_t location;
  float range_min;
  float range_max;
  uint32_t offset;
  uint32_t size;
  int mutable_field;
  int has_range;
  int has_default_attr;
  int colour;
  int advanced;
  int nointerpolation;
} csh_field_decl;

typedef struct csh_uniform_decl {
  cshader_string name;
  csh_binding bind;
  csh_field_decl fields[CSHADER_MAX_FIELDS];
  uint32_t field_count;
  uint32_t size;
} csh_uniform_decl;

typedef struct csh_io_decl {
  cshader_string name;
  csh_field_decl fields[CSHADER_MAX_FIELDS];
  uint32_t field_count;
  int output_struct;
} csh_io_decl;

typedef struct csh_stage_decl {
  cshader_stage kind;
  cshader_string name;
  cshader_string params;
  cshader_string return_type;
  cshader_string body;
  int32_t target_index;
} csh_stage_decl;

typedef struct csh_function_decl {
  cshader_string return_type;
  cshader_string name;
  cshader_string params;
  cshader_string body;
} csh_function_decl;

typedef struct csh_pass_decl {
  cshader_string name;
  cshader_string vertex;
  cshader_string fragment;
  cshader_string compute;
  cshader_string blend;
  cshader_string cull;
  cshader_string depth;
} csh_pass_decl;

typedef struct csh_program {
  cshader_string name;
  csh_resource_decl resources[CSHADER_MAX_RESOURCES];
  uint32_t resource_count;
  csh_uniform_decl uniforms[CSHADER_MAX_UNIFORMS];
  uint32_t uniform_count;
  csh_io_decl ios[CSHADER_MAX_IO];
  uint32_t io_count;
  csh_function_decl functions[CSHADER_MAX_FUNCTIONS];
  uint32_t function_count;
  csh_stage_decl stages[CSHADER_MAX_STAGES];
  uint32_t stage_count;
  csh_pass_decl passes[CSHADER_MAX_PASSES];
  uint32_t pass_count;
} csh_program;

typedef struct csh_parser {
  cshader_string src;
  size_t pos;
  int failed;
} csh_parser;

typedef struct csh_writer {
  csh_pool *pool;
  char *data;
  size_t size;
  size_t capacity;
  int failed;
  cshader_string error_message;
} csh_writer;


static void csh_writer_errorf(csh_writer *w, const char *fmt, ...) {
  char buffer[512];
  va_list args;
  int needed;
  CSHADER_ASSERT(w);
  if (w->error_message.size == 0 && fmt) {
    va_start(args, fmt);
    needed = vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    if (needed > 0) {
      if ((size_t)needed >= sizeof(buffer)) needed = (int)sizeof(buffer) - 1;
      w->error_message = csh_pool_copy_string(w->pool, (cshader_string){buffer, (size_t)needed});
    }
  }
  w->failed = 1;
}

static int csh_char_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int csh_char_alpha(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int csh_char_digit(char c) {
  return c >= '0' && c <= '9';
}

static int csh_char_ident_start(char c) {
  return csh_char_alpha(c) || c == '_';
}

static int csh_char_ident(char c) {
  return csh_char_ident_start(c) || csh_char_digit(c);
}

static char csh_char_lower(char c) {
  if (c >= 'A' && c <= 'Z') {
    return (char)(c - 'A' + 'a');
  }
  return c;
}

static cshader_string csh_slice(cshader_string src, size_t start, size_t end) {
  CSHADER_ASSERT(end >= start);
  cshader_string result = {0};
  result.data = src.data + start;
  result.size = end - start;
  return result;
}

static cshader_string csh_trim(cshader_string value) {
  while (value.size > 0 && csh_char_space(value.data[0])) {
    value.data += 1;
    value.size -= 1;
  }
  while (value.size > 0 && csh_char_space(value.data[value.size - 1])) {
    value.size -= 1;
  }
  return value;
}

static int csh_eq_cstr(cshader_string value, const char *cstr) {
  CSHADER_ASSERT(cstr);
  size_t len = (size_t)strlen(cstr);
  return value.size == len && strncmp(value.data, cstr, (size_t)len) == 0;
}

static int csh_starts_cstr(cshader_string value, const char *cstr) {
  CSHADER_ASSERT(cstr);
  size_t len = (size_t)strlen(cstr);
  return value.size >= len && strncmp(value.data, cstr, (size_t)len) == 0;
}

static int32_t csh_parse_i32(cshader_string value, int32_t fallback) {
  value = csh_trim(value);
  char buf[64] = {0};
  size_t copy = value.size < sizeof(buf) - 1 ? value.size : sizeof(buf) - 1;
  memcpy(buf, value.data, (size_t)copy);
  char *end = NULL;
  long parsed = strtol(buf, &end, 10);
  return end != buf ? (int32_t)parsed : fallback;
}

static float csh_parse_f32(cshader_string value, float fallback) {
  value = csh_trim(value);
  char buf[64] = {0};
  size_t copy = value.size < sizeof(buf) - 1 ? value.size : sizeof(buf) - 1;
  memcpy(buf, value.data, (size_t)copy);
  char *end = NULL;
  double parsed = strtod(buf, &end);
  return end != buf ? (float)parsed : fallback;
}

static cshader_string csh_strip_quotes(cshader_string value) {
  value = csh_trim(value);
  if (value.size >= 2 && value.data[0] == '"' && value.data[value.size - 1] == '"') {
    value.data += 1;
    value.size -= 2;
  }
  return value;
}

static void csh_fail(csh_parser *p) {
  CSHADER_ASSERT(p);
  p->failed = 1;
}

static void csh_skip_ws(csh_parser *p) {
  CSHADER_ASSERT(p);
  while (p->pos < p->src.size) {
    char c = p->src.data[p->pos];
    if (csh_char_space(c)) {
      p->pos += 1;
      continue;
    }
    if (c == '/' && p->pos + 1 < p->src.size && p->src.data[p->pos + 1] == '/') {
      p->pos += 2;
      while (p->pos < p->src.size && p->src.data[p->pos] != '\n') {
        p->pos += 1;
      }
      continue;
    }
    if (c == '/' && p->pos + 1 < p->src.size && p->src.data[p->pos + 1] == '*') {
      p->pos += 2;
      while (p->pos + 1 < p->src.size && !(p->src.data[p->pos] == '*' && p->src.data[p->pos + 1] == '/')) {
        p->pos += 1;
      }
      if (p->pos + 1 < p->src.size) {
        p->pos += 2;
      }
      continue;
    }
    break;
  }
}

static int csh_peek_char(csh_parser *p, char c) {
  CSHADER_ASSERT(p);
  csh_skip_ws(p);
  return p->pos < p->src.size && p->src.data[p->pos] == c;
}

static int csh_match_char(csh_parser *p, char c) {
  CSHADER_ASSERT(p);
  csh_skip_ws(p);
  if (p->pos < p->src.size && p->src.data[p->pos] == c) {
    p->pos += 1;
    return 1;
  }
  return 0;
}

static int csh_expect_char(csh_parser *p, char c) {
  if (!csh_match_char(p, c)) {
    csh_fail(p);
    return 0;
  }
  return 1;
}

static int csh_match_keyword(csh_parser *p, const char *keyword) {
  CSHADER_ASSERT(p);
  CSHADER_ASSERT(keyword);
  csh_skip_ws(p);
  size_t len = (size_t)strlen(keyword);
  if (p->pos + len > p->src.size) {
    return 0;
  }
  if (strncmp(p->src.data + p->pos, keyword, (size_t)len) != 0) {
    return 0;
  }
  if (p->pos + len < p->src.size && csh_char_ident(p->src.data[p->pos + len])) {
    return 0;
  }
  if (p->pos > 0 && csh_char_ident(p->src.data[p->pos - 1])) {
    return 0;
  }
  p->pos += len;
  return 1;
}

static cshader_string csh_parse_ident(csh_parser *p) {
  CSHADER_ASSERT(p);
  csh_skip_ws(p);
  size_t start = p->pos;
  if (start >= p->src.size || !csh_char_ident_start(p->src.data[start])) {
    csh_fail(p);
    return CSHADER_STRING_ZERO;
  }
  p->pos += 1;
  while (p->pos < p->src.size && csh_char_ident(p->src.data[p->pos])) {
    p->pos += 1;
  }
  return csh_slice(p->src, start, p->pos);
}

static cshader_string csh_parse_balanced(csh_parser *p, char open, char close) {
  CSHADER_ASSERT(p);
  csh_skip_ws(p);
  if (p->pos >= p->src.size || p->src.data[p->pos] != open) {
    csh_fail(p);
    return CSHADER_STRING_ZERO;
  }

  p->pos += 1;
  size_t start = p->pos;
  uint32_t depth = 1;
  int in_string = 0;
  while (p->pos < p->src.size && depth > 0) {
    char c = p->src.data[p->pos];
    if (in_string) {
      if (c == '\\' && p->pos + 1 < p->src.size) {
        p->pos += 2;
        continue;
      }
      if (c == '"') {
        in_string = 0;
      }
      p->pos += 1;
      continue;
    }
    if (c == '"') {
      in_string = 1;
      p->pos += 1;
      continue;
    }
    if (c == '/' && p->pos + 1 < p->src.size && p->src.data[p->pos + 1] == '/') {
      p->pos += 2;
      while (p->pos < p->src.size && p->src.data[p->pos] != '\n') {
        p->pos += 1;
      }
      continue;
    }
    if (c == '/' && p->pos + 1 < p->src.size && p->src.data[p->pos + 1] == '*') {
      p->pos += 2;
      while (p->pos + 1 < p->src.size && !(p->src.data[p->pos] == '*' && p->src.data[p->pos + 1] == '/')) {
        p->pos += 1;
      }
      if (p->pos + 1 < p->src.size) {
        p->pos += 2;
      }
      continue;
    }
    if (c == open) {
      depth += 1;
    } else if (c == close) {
      depth -= 1;
      if (depth == 0) {
        cshader_string result = csh_slice(p->src, start, p->pos);
        p->pos += 1;
        return result;
      }
    }
    p->pos += 1;
  }

  csh_fail(p);
  return CSHADER_STRING_ZERO;
}

static cshader_string csh_parse_until_char(csh_parser *p, char end) {
  CSHADER_ASSERT(p);
  csh_skip_ws(p);
  size_t start = p->pos;
  uint32_t paren_depth = 0;
  int in_string = 0;
  while (p->pos < p->src.size) {
    char c = p->src.data[p->pos];
    if (in_string) {
      if (c == '\\' && p->pos + 1 < p->src.size) {
        p->pos += 2;
        continue;
      }
      if (c == '"') {
        in_string = 0;
      }
      p->pos += 1;
      continue;
    }
    if (c == '"') {
      in_string = 1;
    } else if (c == '(') {
      paren_depth += 1;
    } else if (c == ')' && paren_depth > 0) {
      paren_depth -= 1;
    } else if (c == end && paren_depth == 0) {
      cshader_string result = csh_trim(csh_slice(p->src, start, p->pos));
      p->pos += 1;
      return result;
    }
    p->pos += 1;
  }

  csh_fail(p);
  return CSHADER_STRING_ZERO;
}

static csh_attr *find_attr(csh_attr_list *attrs, const char *name) {
  CSHADER_ASSERT(attrs);
  CSHADER_ASSERT(name);
  for (uint32_t index = 0; index < attrs->count; index += 1) {
    if (csh_eq_cstr(attrs->attrs[index].name, name)) {
      return &attrs->attrs[index];
    }
  }
  return NULL;
}

static csh_attr_list csh_parse_attrs(csh_parser *p) {
  CSHADER_ASSERT(p);
  csh_attr_list result = {0};
  for (;;) {
    csh_skip_ws(p);
    if (p->pos >= p->src.size || p->src.data[p->pos] != '@') {
      break;
    }
    p->pos += 1;
    if (result.count >= CSHADER_MAX_ATTRS) {
      csh_fail(p);
      return result;
    }
    csh_attr *a = &result.attrs[result.count];
    result.count += 1;
    a->name = csh_parse_ident(p);
    csh_skip_ws(p);
    if (p->pos < p->src.size && p->src.data[p->pos] == '(') {
      a->args = csh_parse_balanced(p, '(', ')');
    }
  }
  return result;
}

static csh_binding csh_parse_binding(csh_parser *p) {
  csh_binding result = {0};
  result.index = 0;
  result.space = 0;
  result.kind = csh_parse_ident(p);
  cshader_string args = csh_parse_balanced(p, '(', ')');
  size_t comma = 0;
  while (comma < args.size && args.data[comma] != ',') {
    comma += 1;
  }
  if (comma < args.size) {
    result.index = csh_parse_i32(csh_slice(args, 0, comma), 0);
    result.space = csh_parse_i32(csh_slice(args, comma + 1, args.size), 0);
  } else {
    result.index = csh_parse_i32(args, 0);
  }
  return result;
}

static void csh_parse_semantic_args(csh_field_decl *field, cshader_string args) {
  CSHADER_ASSERT(field);
  args = csh_trim(args);
  field->semantic_index = -1;
  if (args.size == 0) {
    return;
  }
  if (args.data[0] == '"') {
    size_t end_quote = 1;
    while (end_quote < args.size && args.data[end_quote] != '"') {
      end_quote += 1;
    }
    if (end_quote < args.size) {
      field->semantic_name = csh_slice(args, 1, end_quote);
      size_t comma = end_quote + 1;
      while (comma < args.size && args.data[comma] != ',') {
        comma += 1;
      }
      if (comma < args.size) {
        field->semantic_index = csh_parse_i32(csh_slice(args, comma + 1, args.size), -1);
      }
      return;
    }
  }
  field->semantic_name = args;
}

static void csh_apply_field_attrs(csh_field_decl *field, csh_attr_list *attrs) {
  CSHADER_ASSERT(field);
  CSHADER_ASSERT(attrs);
  field->semantic_index = -1;
  field->location = -1;
  field->ui = CSHADER_STRING_LIT("value");

  if (find_attr(attrs, "mutable") != NULL) {
    field->mutable_field = 1;
  }
  if (find_attr(attrs, "colour") != NULL) {
    field->colour = 1;
    field->ui = CSHADER_STRING_LIT("colour");
  }
  if (find_attr(attrs, "advanced") != NULL) {
    field->advanced = 1;
  }
  if (find_attr(attrs, "nointerpolation") != NULL) {
    field->nointerpolation = 1;
  }
  csh_attr *label = find_attr(attrs, "label");
  if (label != NULL) {
    field->label = csh_strip_quotes(label->args);
  }
  csh_attr *category = find_attr(attrs, "category");
  if (category != NULL) {
    field->category = csh_strip_quotes(category->args);
  }
  csh_attr *unit = find_attr(attrs, "unit");
  if (unit != NULL) {
    field->unit = csh_strip_quotes(unit->args);
  }
  csh_attr *range = find_attr(attrs, "range");
  if (range != NULL) {
    cshader_string args = range->args;
    size_t comma = 0;
    while (comma < args.size && args.data[comma] != ',') {
      comma += 1;
    }
    if (comma < args.size) {
      field->range_min = csh_parse_f32(csh_slice(args, 0, comma), 0.0f);
      field->range_max = csh_parse_f32(csh_slice(args, comma + 1, args.size), 1.0f);
      field->has_range = 1;
      if (!field->colour) {
        field->ui = CSHADER_STRING_LIT("slider");
      }
    }
  }
  csh_attr *default_attr = find_attr(attrs, "default");
  if (default_attr != NULL) {
    field->default_value = csh_trim(default_attr->args);
    field->has_default_attr = 1;
  }
  csh_attr *location = find_attr(attrs, "location");
  if (location != NULL) {
    field->location = csh_parse_i32(location->args, -1);
  }
  csh_attr *semantic = find_attr(attrs, "semantic");
  if (semantic != NULL) {
    csh_parse_semantic_args(field, semantic->args);
  }
}

static csh_field_decl csh_parse_field(csh_parser *p) {
  csh_attr_list attrs = csh_parse_attrs(p);
  csh_field_decl field = {0};
  csh_apply_field_attrs(&field, &attrs);
  field.type = csh_parse_ident(p);
  field.name = csh_parse_ident(p);
  csh_skip_ws(p);
  if (csh_match_char(p, ':')) {
    cshader_string semantic = csh_parse_until_char(p, ';');
    field.semantic_name = csh_trim(semantic);
    field.semantic_index = -1;
    return field;
  }
  if (csh_match_char(p, '=')) {
    field.default_value = csh_parse_until_char(p, ';');
  } else {
    csh_expect_char(p, ';');
  }
  return field;
}

static void csh_parse_resource(csh_parser *p, csh_program *out) {
  CSHADER_ASSERT(out);
  if (out->resource_count >= CSHADER_MAX_RESOURCES) {
    csh_fail(p);
    return;
  }

  csh_resource_decl *resource = &out->resources[out->resource_count];
  out->resource_count += 1;
  csh_skip_ws(p);
  size_t type_start = p->pos;
  while (p->pos < p->src.size && !csh_char_space(p->src.data[p->pos])) {
    p->pos += 1;
  }
  resource->type = csh_trim(csh_slice(p->src, type_start, p->pos));
  resource->name = csh_parse_ident(p);
  csh_expect_char(p, ':');
  resource->bind = csh_parse_binding(p);
  csh_expect_char(p, ';');
}

static void csh_parse_uniform(csh_parser *p, csh_program *out) {
  CSHADER_ASSERT(out);
  if (out->uniform_count >= CSHADER_MAX_UNIFORMS) {
    csh_fail(p);
    return;
  }

  csh_uniform_decl *uniform = &out->uniforms[out->uniform_count];
  out->uniform_count += 1;
  uniform->name = csh_parse_ident(p);
  csh_expect_char(p, ':');
  uniform->bind = csh_parse_binding(p);
  csh_expect_char(p, '{');
  while (!p->failed && !csh_peek_char(p, '}')) {
    if (uniform->field_count >= CSHADER_MAX_FIELDS) {
      csh_fail(p);
      return;
    }
    uniform->fields[uniform->field_count] = csh_parse_field(p);
    uniform->field_count += 1;
  }
  csh_expect_char(p, '}');
  csh_match_char(p, ';');
}

static void csh_parse_io(csh_parser *p, csh_program *out, int output_struct) {
  CSHADER_ASSERT(out);
  if (out->io_count >= CSHADER_MAX_IO) {
    csh_fail(p);
    return;
  }

  csh_io_decl *io = &out->ios[out->io_count];
  out->io_count += 1;
  io->output_struct = output_struct;
  io->name = csh_parse_ident(p);
  csh_expect_char(p, '{');
  while (!p->failed && !csh_peek_char(p, '}')) {
    if (io->field_count >= CSHADER_MAX_FIELDS) {
      csh_fail(p);
      return;
    }
    io->fields[io->field_count] = csh_parse_field(p);
    io->field_count += 1;
  }
  csh_expect_char(p, '}');
  csh_match_char(p, ';');
}

static cshader_stage csh_stage_kind_from_keyword(const char *keyword) {
  if (strcmp(keyword, "vertex") == 0) {
    return CSHADER_STAGE_VERTEX;
  }
  if (strcmp(keyword, "fragment") == 0) {
    return CSHADER_STAGE_FRAGMENT;
  }
  if (strcmp(keyword, "compute") == 0) {
    return CSHADER_STAGE_COMPUTE;
  }
  if (strcmp(keyword, "geometry") == 0) {
    return CSHADER_STAGE_GEOMETRY;
  }
  if (strcmp(keyword, "hull") == 0) {
    return CSHADER_STAGE_HULL;
  }
  if (strcmp(keyword, "domain") == 0) {
    return CSHADER_STAGE_DOMAIN;
  }
  if (strcmp(keyword, "mesh") == 0) {
    return CSHADER_STAGE_MESH;
  }
  if (strcmp(keyword, "task") == 0) {
    return CSHADER_STAGE_TASK;
  }
  if (strcmp(keyword, "ray_generation") == 0 || strcmp(keyword, "raygen") == 0) {
    return CSHADER_STAGE_RAY_GENERATION;
  }
  if (strcmp(keyword, "ray_miss") == 0 || strcmp(keyword, "miss") == 0) {
    return CSHADER_STAGE_RAY_MISS;
  }
  if (strcmp(keyword, "ray_closest_hit") == 0 || strcmp(keyword, "closest_hit") == 0) {
    return CSHADER_STAGE_RAY_CLOSEST_HIT;
  }
  return CSHADER_STAGE_COUNT;
}

static void csh_parse_stage(csh_parser *p, csh_program *out, const char *keyword) {
  CSHADER_ASSERT(out);
  CSHADER_ASSERT(keyword);
  if (out->stage_count >= CSHADER_MAX_STAGES) {
    csh_fail(p);
    return;
  }

  csh_stage_decl *stage = &out->stages[out->stage_count];
  out->stage_count += 1;
  stage->target_index = -1;
  stage->kind = csh_stage_kind_from_keyword(keyword);
  stage->name = csh_parse_ident(p);
  stage->params = csh_parse_balanced(p, '(', ')');
  csh_skip_ws(p);
  if (p->pos + 1 >= p->src.size || p->src.data[p->pos] != '-' || p->src.data[p->pos + 1] != '>') {
    csh_fail(p);
    return;
  }
  p->pos += 2;
  csh_attr_list attrs = csh_parse_attrs(p);
  csh_attr *target = find_attr(&attrs, "target");
  if (target != NULL) {
    stage->target_index = csh_parse_i32(target->args, 0);
  }
  csh_skip_ws(p);
  size_t type_start = p->pos;
  while (p->pos < p->src.size && p->src.data[p->pos] != '{') {
    p->pos += 1;
  }
  stage->return_type = csh_trim(csh_slice(p->src, type_start, p->pos));
  stage->body = csh_parse_balanced(p, '{', '}');
}

static void csh_parse_function(csh_parser *p, csh_program *out) {
  CSHADER_ASSERT(out);
  if (out->function_count >= CSHADER_MAX_FUNCTIONS) {
    csh_fail(p);
    return;
  }

  csh_function_decl *function = &out->functions[out->function_count];
  out->function_count += 1;
  function->return_type = csh_parse_ident(p);
  function->name = csh_parse_ident(p);
  function->params = csh_parse_balanced(p, '(', ')');
  function->body = csh_parse_balanced(p, '{', '}');
}

static void csh_parse_pass(csh_parser *p, csh_program *out) {
  CSHADER_ASSERT(out);
  if (out->pass_count >= CSHADER_MAX_PASSES) {
    csh_fail(p);
    return;
  }

  csh_pass_decl *pass = &out->passes[out->pass_count];
  out->pass_count += 1;
  pass->name = csh_parse_ident(p);
  csh_expect_char(p, '{');
  while (!p->failed && !csh_peek_char(p, '}')) {
    if (csh_match_keyword(p, "vertex")) {
      pass->vertex = csh_parse_ident(p);
      csh_expect_char(p, ';');
    } else if (csh_match_keyword(p, "fragment")) {
      pass->fragment = csh_parse_ident(p);
      csh_expect_char(p, ';');
    } else if (csh_match_keyword(p, "compute")) {
      pass->compute = csh_parse_ident(p);
      csh_expect_char(p, ';');
    } else if (csh_match_keyword(p, "blend")) {
      pass->blend = csh_parse_ident(p);
      csh_expect_char(p, ';');
    } else if (csh_match_keyword(p, "cull")) {
      pass->cull = csh_parse_ident(p);
      csh_expect_char(p, ';');
    } else if (csh_match_keyword(p, "depth")) {
      pass->depth = csh_parse_ident(p);
      csh_expect_char(p, ';');
    } else {
      csh_fail(p);
    }
  }
  csh_expect_char(p, '}');
  csh_match_char(p, ';');
}

static int csh_parse_program(cshader_string source, csh_program *out) {
  CSHADER_ASSERT(out);
  memset(out, 0, sizeof(*out));

  csh_parser p = {0};
  p.src = source;
  if (!csh_match_keyword(&p, "shader")) {
    return 0;
  }
  out->name = csh_parse_ident(&p);
  csh_expect_char(&p, '{');
  while (!p.failed && !csh_peek_char(&p, '}')) {
    csh_parse_attrs(&p);
    if (csh_match_keyword(&p, "resource")) {
      csh_parse_resource(&p, out);
    } else if (csh_match_keyword(&p, "uniform")) {
      csh_parse_uniform(&p, out);
    } else if (csh_match_keyword(&p, "input")) {
      csh_parse_io(&p, out, 0);
    } else if (csh_match_keyword(&p, "output")) {
      csh_parse_io(&p, out, 1);
    } else if (csh_match_keyword(&p, "vertex")) {
      csh_parse_stage(&p, out, "vertex");
    } else if (csh_match_keyword(&p, "fragment")) {
      csh_parse_stage(&p, out, "fragment");
    } else if (csh_match_keyword(&p, "compute")) {
      csh_parse_stage(&p, out, "compute");
    } else if (csh_match_keyword(&p, "geometry")) {
      csh_parse_stage(&p, out, "geometry");
    } else if (csh_match_keyword(&p, "hull")) {
      csh_parse_stage(&p, out, "hull");
    } else if (csh_match_keyword(&p, "domain")) {
      csh_parse_stage(&p, out, "domain");
    } else if (csh_match_keyword(&p, "mesh")) {
      csh_parse_stage(&p, out, "mesh");
    } else if (csh_match_keyword(&p, "task")) {
      csh_parse_stage(&p, out, "task");
    } else if (csh_match_keyword(&p, "ray_generation")) {
      csh_parse_stage(&p, out, "ray_generation");
    } else if (csh_match_keyword(&p, "raygen")) {
      csh_parse_stage(&p, out, "raygen");
    } else if (csh_match_keyword(&p, "ray_miss")) {
      csh_parse_stage(&p, out, "ray_miss");
    } else if (csh_match_keyword(&p, "miss")) {
      csh_parse_stage(&p, out, "miss");
    } else if (csh_match_keyword(&p, "ray_closest_hit")) {
      csh_parse_stage(&p, out, "ray_closest_hit");
    } else if (csh_match_keyword(&p, "closest_hit")) {
      csh_parse_stage(&p, out, "closest_hit");
    } else if (csh_match_keyword(&p, "function")) {
      csh_parse_function(&p, out);
    } else if (csh_match_keyword(&p, "pass")) {
      csh_parse_pass(&p, out);
    } else {
      csh_fail(&p);
    }
  }
  csh_expect_char(&p, '}');
  return !p.failed;
}

static csh_writer csh_writer_begin(csh_pool *temp_pool, size_t capacity) {
  CSHADER_ASSERT(temp_pool);
  csh_writer result = {0};
  result.pool = temp_pool;
  result.data = (char *)csh_pool_push(temp_pool, capacity, CSHADER_ALIGNOF(char));
  CSHADER_ASSERT(result.data);
  result.capacity = capacity;
  result.size = 0;
  result.data[0] = '\0';
  return result;
}

static void csh_write_bytes(csh_writer *w, char *data, size_t size) {
  CSHADER_ASSERT(w);
  CSHADER_ASSERT(data || size == 0);
  if (w->failed || w->size + size + 1 > w->capacity) {
    w->failed = 1;
    return;
  }
  memcpy(w->data + w->size, data, (size_t)size);
  w->size += size;
  w->data[w->size] = '\0';
}

static void csh_write_string(csh_writer *w, cshader_string text) {
  csh_write_bytes(w, text.data, text.size);
}

static void csh_write_cstr(csh_writer *w, const char *text) {
  CSHADER_ASSERT(text);
  csh_write_bytes(w, (char *)text, (size_t)strlen(text));
}

static void csh_writef(csh_writer *w, const char *fmt, ...) {
  CSHADER_ASSERT(w);
  CSHADER_ASSERT(fmt);
  char buf[8192];
  va_list args;
  va_start(args, fmt);
  int needed = vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  if (needed < 0 || (size_t)needed >= sizeof(buf)) {
    w->failed = 1;
    return;
  }
  csh_write_bytes(w, buf, (size_t)needed);
}

static cshader_string csh_writer_finish(csh_writer *w) {
  CSHADER_ASSERT(w);
  cshader_string result = {0};
  result.data = w->data;
  result.size = w->size;
  return result;
}

static uint32_t csh_align_pow2(uint32_t value, uint32_t align) {
  return (value + align - 1) & ~(align - 1);
}

static uint32_t csh_type_size(cshader_string type) {
  if (csh_eq_cstr(type, "bool") || csh_eq_cstr(type, "int") || csh_eq_cstr(type, "uint") || csh_eq_cstr(type, "float")) {
    return 4;
  }
  if (csh_eq_cstr(type, "float2") || csh_eq_cstr(type, "int2") || csh_eq_cstr(type, "uint2")) {
    return 8;
  }
  if (csh_eq_cstr(type, "float3") || csh_eq_cstr(type, "int3") || csh_eq_cstr(type, "uint3")) {
    return 12;
  }
  if (csh_eq_cstr(type, "float4") || csh_eq_cstr(type, "int4") || csh_eq_cstr(type, "uint4")) {
    return 16;
  }
  if (csh_eq_cstr(type, "float4x4")) {
    return 64;
  }
  return 4;
}

static uint32_t csh_type_align(cshader_string type) {
  uint32_t size = csh_type_size(type);
  if (size >= 16) {
    return 16;
  }
  if (size == 8) {
    return 8;
  }
  return 4;
}

static void csh_layout_uniforms(csh_program *p) {
  CSHADER_ASSERT(p);
  for (uint32_t uniform_index = 0; uniform_index < p->uniform_count; uniform_index += 1) {
    csh_uniform_decl *uniform = &p->uniforms[uniform_index];
    uint32_t offset = 0;
    for (uint32_t field_index = 0; field_index < uniform->field_count; field_index += 1) {
      csh_field_decl *field = &uniform->fields[field_index];
      field->size = csh_type_size(field->type);
      uint32_t align = csh_type_align(field->type);
      offset = csh_align_pow2(offset, align);
      uint32_t register_offset = offset & 15u;
      if (register_offset + field->size > 16) {
        offset = csh_align_pow2(offset, 16);
      }
      field->offset = offset;
      offset += field->size;
    }
    uniform->size = csh_align_pow2(offset, 16);
  }
}

static void csh_write_padding(csh_writer *w, uint32_t *offset, uint32_t target) {
  CSHADER_ASSERT(offset);
  uint32_t pad_index = 0;
  while (*offset < target) {
    uint32_t remaining = target - *offset;
    if (remaining >= 16) {
      csh_writef(w, "  float4 _pad%u;\n", pad_index);
      *offset += 16;
    } else if (remaining >= 12) {
      csh_writef(w, "  float3 _pad%u;\n", pad_index);
      *offset += 12;
    } else if (remaining >= 8) {
      csh_writef(w, "  float2 _pad%u;\n", pad_index);
      *offset += 8;
    } else {
      csh_writef(w, "  float _pad%u;\n", pad_index);
      *offset += 4;
    }
    pad_index += 1;
  }
}

static void csh_write_alias(csh_writer *w, cshader_string name) {
  CSHADER_ASSERT(w);
  if (name.size == 0) {
    return;
  }
  char first = csh_char_lower(name.data[0]);
  csh_write_bytes(w, &first, 1);
  if (name.size > 1) {
    csh_write_bytes(w, name.data + 1, name.size - 1);
  }
}

static int csh_binding_is(csh_binding *bind, const char *name) {
  CSHADER_ASSERT(bind);
  return csh_eq_cstr(bind->kind, name);
}

static void csh_write_register(csh_writer *w, char reg, csh_binding *bind) {
  CSHADER_ASSERT(bind);
  csh_writef(w, " : register(%c%d, space%d)", reg, bind->index, bind->space);
}

static void csh_write_vk_binding(csh_writer *w, int32_t binding_index, int32_t binding_space) {
  csh_writef(w, "[[vk::binding(%d, %d)]]\n", binding_index, binding_space);
}

static cshader_string csh_texture_inner_type(csh_resource_decl *resource) {
  CSHADER_ASSERT(resource);
  cshader_string type = resource->type;
  for (size_t index = 0; index < type.size; index += 1) {
    if (type.data[index] == '<') {
      size_t start = index + 1;
      size_t end = start;
      while (end < type.size && type.data[end] != '>') {
        end += 1;
      }
      if (end < type.size) {
        return csh_slice(type, start, end);
      }
    }
  }
  return CSHADER_STRING_LIT("float4");
}

static void csh_emit_uniform_structs(csh_writer *w, csh_program *p) {
  for (uint32_t uniform_index = 0; uniform_index < p->uniform_count; uniform_index += 1) {
    csh_uniform_decl *uniform = &p->uniforms[uniform_index];
    csh_writef(w, "struct %.*s\n{\n", (int)uniform->name.size, uniform->name.data);
    uint32_t emitted_offset = 0;
    for (uint32_t field_index = 0; field_index < uniform->field_count; field_index += 1) {
      csh_field_decl *field = &uniform->fields[field_index];
      csh_write_padding(w, &emitted_offset, field->offset);
      csh_writef(w, "  %.*s %.*s;\n", (int)field->type.size, field->type.data, (int)field->name.size, field->name.data);
      emitted_offset += field->size;
    }
    csh_write_padding(w, &emitted_offset, uniform->size);
    csh_write_cstr(w, "};\n\n");
  }
}

static void csh_emit_hlsl_resources(csh_writer *w, csh_program *p, cshader_target target) {
  for (uint32_t resource_index = 0; resource_index < p->resource_count; resource_index += 1) {
    csh_resource_decl *resource = &p->resources[resource_index];
    if (target == CSHADER_TARGET_VULKAN_HLSL) {
      csh_write_vk_binding(w, (int32_t)resource_index, resource->bind.space);
    }
    if (csh_binding_is(&resource->bind, "texture") || csh_binding_is(&resource->bind, "texture_array")) {
      cshader_string inner = csh_texture_inner_type(resource);
      csh_writef(w, "Texture2D<%.*s> %.*s", (int)inner.size, inner.data, (int)resource->name.size, resource->name.data);
      if (csh_binding_is(&resource->bind, "texture_array")) {
        csh_write_cstr(w, "[]");
      }
      csh_write_register(w, 't', &resource->bind);
      csh_write_cstr(w, ";\n\n");
    } else if (csh_binding_is(&resource->bind, "sampler") || csh_binding_is(&resource->bind, "sampler_array")) {
      csh_writef(w, "SamplerState %.*s", (int)resource->name.size, resource->name.data);
      if (csh_binding_is(&resource->bind, "sampler_array")) {
        csh_write_cstr(w, "[]");
      }
      csh_write_register(w, 's', &resource->bind);
      csh_write_cstr(w, ";\n\n");
    }
  }

  for (uint32_t uniform_index = 0; uniform_index < p->uniform_count; uniform_index += 1) {
    csh_uniform_decl *uniform = &p->uniforms[uniform_index];
    if (target == CSHADER_TARGET_VULKAN_HLSL) {
      csh_write_vk_binding(w, (int32_t)(p->resource_count + uniform_index), uniform->bind.space);
    }
    csh_writef(w, "ConstantBuffer<%.*s> ", (int)uniform->name.size, uniform->name.data);
    csh_write_alias(w, uniform->name);
    csh_write_register(w, 'b', &uniform->bind);
    csh_write_cstr(w, ";\n\n");
  }
}

static void csh_emit_io_semantic(csh_writer *w, csh_field_decl *field, cshader_target target) {
  CSHADER_ASSERT(field);
  if (target == CSHADER_TARGET_VULKAN_HLSL && field->location >= 0) {
    csh_writef(w, "  [[vk::location(%d)]]\n", field->location);
  }
  if (field->nointerpolation) {
    csh_write_cstr(w, "  nointerpolation ");
  } else {
    csh_write_cstr(w, "  ");
  }
  csh_writef(w, "%.*s %.*s", (int)field->type.size, field->type.data, (int)field->name.size, field->name.data);
  if (field->semantic_name.size > 0) {
    csh_writef(w, " : %.*s", (int)field->semantic_name.size, field->semantic_name.data);
    if (field->semantic_index >= 0) {
      csh_writef(w, "%d", field->semantic_index);
    }
  } else if (field->location >= 0) {
    csh_writef(w, " : TEXCOORD%d", field->location);
  }
  csh_write_cstr(w, ";\n");
}

static void csh_emit_hlsl_ios(csh_writer *w, csh_program *p, cshader_target target) {
  for (uint32_t io_index = 0; io_index < p->io_count; io_index += 1) {
    csh_io_decl *io = &p->ios[io_index];
    csh_writef(w, "struct %.*s\n{\n", (int)io->name.size, io->name.data);
    for (uint32_t field_index = 0; field_index < io->field_count; field_index += 1) {
      csh_emit_io_semantic(w, &io->fields[field_index], target);
    }
    csh_write_cstr(w, "};\n\n");
  }
}

static csh_uniform_decl *find_uniform_for_field(csh_program *p, cshader_string ident) {
  CSHADER_ASSERT(p);
  for (uint32_t uniform_index = 0; uniform_index < p->uniform_count; uniform_index += 1) {
    csh_uniform_decl *uniform = &p->uniforms[uniform_index];
    for (uint32_t field_index = 0; field_index < uniform->field_count; field_index += 1) {
      if (csh_string_equal(uniform->fields[field_index].name, ident)) {
        return uniform;
      }
    }
  }
  return NULL;
}

static int csh_previous_nonspace_dot(cshader_string body, size_t pos) {
  while (pos > 0) {
    pos -= 1;
    char c = body.data[pos];
    if (!csh_char_space(c)) {
      return c == '.';
    }
  }
  return 0;
}

static size_t csh_skip_space_in_body(cshader_string body, size_t pos) {
  while (pos < body.size && csh_char_space(body.data[pos])) {
    pos += 1;
  }
  return pos;
}

static int csh_parse_call_args(cshader_string body, size_t open_pos, cshader_string *args, uint32_t arg_cap, uint32_t *out_count, size_t *out_end) {
  CSHADER_ASSERT(args);
  CSHADER_ASSERT(out_count);
  CSHADER_ASSERT(out_end);
  if (open_pos >= body.size || body.data[open_pos] != '(') {
    return 0;
  }
  size_t start = open_pos + 1;
  size_t arg_start = start;
  uint32_t depth = 1;
  uint32_t count = 0;
  for (size_t pos = start; pos < body.size; pos += 1) {
    char c = body.data[pos];
    if (c == '(') {
      depth += 1;
    } else if (c == ')') {
      depth -= 1;
      if (depth == 0) {
        if (count < arg_cap) {
          args[count] = csh_trim(csh_slice(body, arg_start, pos));
          count += 1;
        }
        *out_count = count;
        *out_end = pos + 1;
        return 1;
      }
    } else if (c == ',' && depth == 1) {
      if (count < arg_cap) {
        args[count] = csh_trim(csh_slice(body, arg_start, pos));
        count += 1;
      }
      arg_start = pos + 1;
    }
  }
  return 0;
}

static void csh_write_transformed_body(csh_writer *w, csh_program *p, cshader_string body, cshader_target target, int fragment_out) {
  CSHADER_ASSERT(p);
  int return_out = 0;
  for (size_t pos = 0; pos < body.size;) {
    char c = body.data[pos];
    if (csh_char_ident_start(c)) {
      size_t start = pos;
      pos += 1;
      while (pos < body.size && csh_char_ident(body.data[pos])) {
        pos += 1;
      }
      cshader_string ident = csh_slice(body, start, pos);
      size_t call_pos = csh_skip_space_in_body(body, pos);
      if ((csh_eq_cstr(ident, "sample") || csh_eq_cstr(ident, "sample_level")) && call_pos < body.size && body.data[call_pos] == '(') {
        cshader_string args[4] = {0};
        uint32_t arg_count = 0;
        size_t end = call_pos;
        if (csh_parse_call_args(body, call_pos, args, CSHADER_ARRAY_COUNT(args), &arg_count, &end) && ((csh_eq_cstr(ident, "sample") && arg_count == 3) || (csh_eq_cstr(ident, "sample_level") && arg_count == 4))) {
          if (target == CSHADER_TARGET_METAL) {
            csh_writef(w, "%.*s.sample(%.*s, %.*s", (int)args[0].size, args[0].data, (int)args[1].size, args[1].data, (int)args[2].size, args[2].data);
            if (arg_count == 4) {
              csh_writef(w, ", level(%.*s)", (int)args[3].size, args[3].data);
            }
            csh_write_cstr(w, ")");
          } else {
            csh_writef(w, "%.*s.%s(%.*s, %.*s", (int)args[0].size, args[0].data, arg_count == 4 ? "SampleLevel" : "Sample", (int)args[1].size, args[1].data, (int)args[2].size, args[2].data);
            if (arg_count == 4) {
              csh_writef(w, ", %.*s", (int)args[3].size, args[3].data);
            }
            csh_write_cstr(w, ")");
          }
          pos = end;
          continue;
        }
      }
      if (fragment_out && csh_eq_cstr(ident, "return")) {
        csh_write_cstr(w, "output.colour =");
        return_out = 1;
        continue;
      }
      if (target != CSHADER_TARGET_METAL && csh_eq_cstr(ident, "mix")) {
        csh_write_cstr(w, "lerp");
        continue;
      }
      if (target != CSHADER_TARGET_METAL && csh_eq_cstr(ident, "fract")) {
        csh_write_cstr(w, "frac");
        continue;
      }
      if (target == CSHADER_TARGET_METAL && csh_eq_cstr(ident, "discard")) {
        csh_write_cstr(w, "discard_fragment");
        continue;
      }
      csh_uniform_decl *uniform = csh_previous_nonspace_dot(body, start) ? NULL : find_uniform_for_field(p, ident);
      if (uniform != NULL) {
        csh_write_alias(w, uniform->name);
        csh_write_cstr(w, ".");
        csh_write_string(w, ident);
      } else {
        csh_write_string(w, ident);
      }
      continue;
    }
    if (return_out && c == ';') {
      csh_write_cstr(w, ";\n  return output;");
      return_out = 0;
      pos += 1;
      continue;
    }
    csh_write_bytes(w, body.data + pos, 1);
    pos += 1;
  }
}

static int csh_stage_unsupported(csh_stage_decl *stage) {
  CSHADER_ASSERT(stage);
  return stage->kind != CSHADER_STAGE_VERTEX && stage->kind != CSHADER_STAGE_FRAGMENT && stage->kind != CSHADER_STAGE_COMPUTE;
}

static const char *csh_stage_kind_label(cshader_stage kind) {
  switch (kind) {
  case CSHADER_STAGE_VERTEX:
    return "vertex";
  case CSHADER_STAGE_FRAGMENT:
    return "fragment";
  case CSHADER_STAGE_COMPUTE:
    return "compute";
  case CSHADER_STAGE_GEOMETRY:
    return "geometry";
  case CSHADER_STAGE_HULL:
    return "hull";
  case CSHADER_STAGE_DOMAIN:
    return "domain";
  case CSHADER_STAGE_MESH:
    return "mesh";
  case CSHADER_STAGE_TASK:
    return "task";
  case CSHADER_STAGE_RAY_GENERATION:
    return "ray_generation";
  case CSHADER_STAGE_RAY_MISS:
    return "ray_miss";
  case CSHADER_STAGE_RAY_CLOSEST_HIT:
    return "ray_closest_hit";
  default:
    return "unknown";
  }
}

static void csh_emit_fragment_out(csh_writer *w, csh_stage_decl *stage) {
  CSHADER_ASSERT(stage);
  csh_write_cstr(w, "struct FragmentOut\n{\n");
  csh_writef(w, "  [[vk::location(%d)]]\n", stage->target_index < 0 ? 0 : stage->target_index);
  csh_writef(w, "  %.*s colour : SV_Target%d;\n", (int)stage->return_type.size, stage->return_type.data, stage->target_index < 0 ? 0 : stage->target_index);
  csh_write_cstr(w, "};\n\n");
}

static void csh_emit_hlsl_functions(csh_writer *w, csh_program *p, cshader_target target) {
  for (uint32_t function_index = 0; function_index < p->function_count; function_index += 1) {
    csh_function_decl *function = &p->functions[function_index];
    csh_writef(w, "%.*s %.*s(%.*s)\n{\n", (int)function->return_type.size, function->return_type.data, (int)function->name.size, function->name.data, (int)function->params.size, function->params.data);
    csh_write_transformed_body(w, p, function->body, target, 0);
    csh_write_cstr(w, "\n}\n\n");
  }
}

static void csh_emit_hlsl_stages(csh_writer *w, csh_program *p, cshader_target target) {
  for (uint32_t stage_index = 0; stage_index < p->stage_count; stage_index += 1) {
    csh_stage_decl *stage = &p->stages[stage_index];
    if (csh_stage_unsupported(stage)) {
      csh_writer_errorf(w, "cshader stage %s is reserved but unsupported in v1", csh_stage_kind_label(stage->kind));
      return;
    }
    int fragment_out = target == CSHADER_TARGET_VULKAN_HLSL && stage->kind == CSHADER_STAGE_FRAGMENT && stage->target_index >= 0;
    if (fragment_out) {
      csh_emit_fragment_out(w, stage);
      csh_writef(w, "FragmentOut %.*s(%.*s)\n{\n  FragmentOut output;\n", (int)stage->name.size, stage->name.data, (int)stage->params.size, stage->params.data);
      csh_write_transformed_body(w, p, stage->body, target, 1);
      csh_write_cstr(w, "\n}\n\n");
    } else {
      csh_writef(w, "%.*s %.*s(%.*s)", (int)stage->return_type.size, stage->return_type.data, (int)stage->name.size, stage->name.data, (int)stage->params.size, stage->params.data);
      if (stage->kind == CSHADER_STAGE_FRAGMENT && stage->target_index >= 0) {
        csh_writef(w, " : SV_Target%d", stage->target_index);
      }
      csh_write_cstr(w, "\n{\n");
      csh_write_transformed_body(w, p, stage->body, target, 0);
      csh_write_cstr(w, "\n}\n\n");
    }
  }
}

static void csh_emit_hlsl(csh_writer *w, csh_program *p, cshader_target target) {
  csh_layout_uniforms(p);
  csh_emit_uniform_structs(w, p);
  csh_emit_hlsl_resources(w, p, target);
  csh_emit_hlsl_ios(w, p, target);
  csh_emit_hlsl_functions(w, p, target);
  csh_emit_hlsl_stages(w, p, target);
}

static void csh_emit_metal_ios(csh_writer *w, csh_program *p) {
  for (uint32_t io_index = 0; io_index < p->io_count; io_index += 1) {
    csh_io_decl *io = &p->ios[io_index];
    csh_writef(w, "struct %.*s\n{\n", (int)io->name.size, io->name.data);
    for (uint32_t field_index = 0; field_index < io->field_count; field_index += 1) {
      csh_field_decl *field = &io->fields[field_index];
      csh_writef(w, "  %.*s %.*s", (int)field->type.size, field->type.data, (int)field->name.size, field->name.data);
      if (field->location >= 0) {
        csh_writef(w, " [[user(locn%d)]]", field->location);
      }
      csh_write_cstr(w, ";\n");
    }
    csh_write_cstr(w, "};\n\n");
  }
}

static void csh_emit_metal_extra_params(csh_writer *w, csh_program *p) {
  for (uint32_t resource_index = 0; resource_index < p->resource_count; resource_index += 1) {
    csh_resource_decl *resource = &p->resources[resource_index];
    csh_write_cstr(w, ",\n  ");
    if (csh_binding_is(&resource->bind, "texture") || csh_binding_is(&resource->bind, "texture_array")) {
      cshader_string inner = csh_texture_inner_type(resource);
      (void)inner;
      csh_writef(w, "texture2d<float> %.*s [[texture(%d)]]", (int)resource->name.size, resource->name.data, resource->bind.index);
    } else if (csh_binding_is(&resource->bind, "sampler") || csh_binding_is(&resource->bind, "sampler_array")) {
      csh_writef(w, "sampler %.*s [[sampler(%d)]]", (int)resource->name.size, resource->name.data, resource->bind.index);
    }
  }
  for (uint32_t uniform_index = 0; uniform_index < p->uniform_count; uniform_index += 1) {
    csh_uniform_decl *uniform = &p->uniforms[uniform_index];
    csh_writef(w, ",\n  constant %.*s &", (int)uniform->name.size, uniform->name.data);
    csh_write_alias(w, uniform->name);
    csh_writef(w, " [[buffer(%d)]]", uniform->bind.index);
  }
}

static void csh_emit_metal_stages(csh_writer *w, csh_program *p) {
  for (uint32_t stage_index = 0; stage_index < p->stage_count; stage_index += 1) {
    csh_stage_decl *stage = &p->stages[stage_index];
    if (csh_stage_unsupported(stage)) {
      csh_writer_errorf(w, "cshader stage %s is reserved but unsupported in v1", csh_stage_kind_label(stage->kind));
      return;
    }
    const char *prefix = "kernel";
    const char *suffix = "compute";
    if (stage->kind == CSHADER_STAGE_VERTEX) {
      prefix = "vertex";
      suffix = "vertex";
    } else if (stage->kind == CSHADER_STAGE_FRAGMENT) {
      prefix = "fragment";
      suffix = "fragment";
    }
    csh_writef(w, "%s %.*s %.*s_%s(", prefix, (int)stage->return_type.size, stage->return_type.data, (int)stage->name.size, stage->name.data, suffix);
    if (stage->params.size > 0) {
      csh_writef(w, "%.*s", (int)stage->params.size, stage->params.data);
    }
    csh_emit_metal_extra_params(w, p);
    csh_write_cstr(w, ")\n{\n");
    csh_write_transformed_body(w, p, stage->body, CSHADER_TARGET_METAL, 0);
    csh_write_cstr(w, "\n}\n\n");
  }
}

static void csh_emit_metal_functions(csh_writer *w, csh_program *p) {
  for (uint32_t function_index = 0; function_index < p->function_count; function_index += 1) {
    csh_function_decl *function = &p->functions[function_index];
    csh_writef(w, "%.*s %.*s(%.*s)\n{\n", (int)function->return_type.size, function->return_type.data, (int)function->name.size, function->name.data, (int)function->params.size, function->params.data);
    csh_write_transformed_body(w, p, function->body, CSHADER_TARGET_METAL, 0);
    csh_write_cstr(w, "\n}\n\n");
  }
}

static void csh_emit_metal(csh_writer *w, csh_program *p) {
  csh_layout_uniforms(p);
  csh_write_cstr(w, "#include <metal_stdlib>\nusing namespace metal;\n\n");
  csh_emit_uniform_structs(w, p);
  csh_emit_metal_ios(w, p);
  csh_emit_metal_functions(w, p);
  csh_emit_metal_stages(w, p);
}

static void csh_write_json_string(csh_writer *w, cshader_string value) {
  csh_write_cstr(w, "\"");
  for (size_t index = 0; index < value.size; index += 1) {
    char c = value.data[index];
    if (c == '"' || c == '\\') {
      csh_write_cstr(w, "\\");
    }
    csh_write_bytes(w, &c, 1);
  }
  csh_write_cstr(w, "\"");
}

static void csh_write_json_default(csh_writer *w, csh_field_decl *field) {
  CSHADER_ASSERT(field);
  cshader_string value = csh_trim(field->default_value);
  if (value.size == 0) {
    csh_write_cstr(w, "null");
    return;
  }
  if (csh_starts_cstr(value, "float2(") || csh_starts_cstr(value, "float3(") || csh_starts_cstr(value, "float4(")) {
    size_t open = 0;
    while (open < value.size && value.data[open] != '(') {
      open += 1;
    }
    if (open < value.size && value.data[value.size - 1] == ')') {
      csh_write_cstr(w, "[");
      csh_write_string(w, csh_trim(csh_slice(value, open + 1, value.size - 1)));
      csh_write_cstr(w, "]");
      return;
    }
  }
  csh_write_string(w, value);
}

static cshader_string csh_build_reflection(csh_pool *pool, csh_program *p) {
  csh_writer w = csh_writer_begin(pool, CSHADER_MB(1));
  csh_pass_decl *pass = p->pass_count > 0 ? &p->passes[0] : NULL;
  csh_write_cstr(&w, "{\n  \"shader\": ");
  csh_write_json_string(&w, p->name);
  csh_write_cstr(&w, ",\n  \"pass\": ");
  if (pass != NULL) {
    csh_write_json_string(&w, pass->name);
  } else {
    csh_write_cstr(&w, "\"\"");
  }
  csh_write_cstr(&w, ",\n  \"uniforms\": [\n");
  int first = 1;
  for (uint32_t uniform_index = 0; uniform_index < p->uniform_count; uniform_index += 1) {
    csh_uniform_decl *uniform = &p->uniforms[uniform_index];
    for (uint32_t field_index = 0; field_index < uniform->field_count; field_index += 1) {
      csh_field_decl *field = &uniform->fields[field_index];
      if (!first) {
        csh_write_cstr(&w, ",\n");
      }
      first = 0;
      csh_write_cstr(&w, "    { \"name\": ");
      csh_write_json_string(&w, field->name);
      csh_write_cstr(&w, ", \"type\": ");
      csh_write_json_string(&w, field->type);
      csh_writef(&w, ", \"offset\": %u, \"size\": %u, \"mutable\": %s, \"ui\": ", field->offset, field->size, field->mutable_field ? "true" : "false");
      csh_write_json_string(&w, field->ui);
      if (field->label.size > 0) {
        csh_write_cstr(&w, ", \"label\": ");
        csh_write_json_string(&w, field->label);
      }
      if (field->category.size > 0) {
        csh_write_cstr(&w, ", \"category\": ");
        csh_write_json_string(&w, field->category);
      }
      if (field->unit.size > 0) {
        csh_write_cstr(&w, ", \"unit\": ");
        csh_write_json_string(&w, field->unit);
      }
      if (field->has_range) {
        csh_writef(&w, ", \"range\": [%g, %g]", field->range_min, field->range_max);
      }
      csh_write_cstr(&w, ", \"default\": ");
      csh_write_json_default(&w, field);
      csh_write_cstr(&w, " }");
    }
  }
  csh_write_cstr(&w, "\n  ]\n}\n");
  return csh_writer_finish(&w);
}

static cshader_result csh_compile_source_internal(csh_pool *temp_pool, cshader_string source, cshader_target target) {
  CSHADER_ASSERT(temp_pool);
  cshader_result result = {0};
  csh_program *p = (csh_program *)csh_pool_push(temp_pool, sizeof(csh_program), CSHADER_ALIGNOF(csh_program));
  CSHADER_ASSERT(p);
  if (!csh_parse_program(source, p)) {
    result.error_message = csh_pool_copy_cstr(temp_pool, "failed to parse cshader source");
    return result;
  }
  csh_layout_uniforms(p);
  csh_writer w = csh_writer_begin(temp_pool, CSHADER_MB(4));
  if (target == CSHADER_TARGET_METAL) {
    csh_emit_metal(&w, p);
  } else if (target == CSHADER_TARGET_VULKAN_HLSL || target == CSHADER_TARGET_D3D12_HLSL) {
    csh_emit_hlsl(&w, p, target);
  } else {
    w.failed = 1;
  }
  if (w.failed) {
    result.error_message = w.error_message.size > 0 ? w.error_message : csh_pool_copy_cstr(temp_pool, "failed to emit cshader target");
    return result;
  }
  result.ok = 1;
  result.source = csh_writer_finish(&w);
  result.reflection_json = csh_build_reflection(temp_pool, p);
  return result;
}


CSHADER_API cshader_result cshader_compile(cshader_string source, cshader_target target) {
  csh_pool temp_pool;
  cshader_result temp;
  cshader_result result;
  csh_pool_init(&temp_pool);
  temp = csh_compile_source_internal(&temp_pool, source, target);
  memset(&result, 0, sizeof(result));
  result.ok = temp.ok;
  if (temp.source.size > 0) result.source = csh_heap_copy(temp.source);
  if (temp.reflection_json.size > 0) result.reflection_json = csh_heap_copy(temp.reflection_json);
  if (temp.error_message.size > 0) result.error_message = csh_heap_copy(temp.error_message);
  if (temp.ok && (!result.source.data || !result.reflection_json.data)) {
    cshader_result_free(&result);
    result = csh_result_error_cstr("out of memory while copying cshader result");
  }
  csh_pool_release(&temp_pool);
  return result;
}

CSHADER_API cshader_result cshader_compile_cstr(const char *source, cshader_target target) {
  cshader_string text;
  if (!source) return csh_result_error_cstr("source is NULL");
  text.data = (char *)source;
  text.size = strlen(source);
  return cshader_compile(text, target);
}

CSHADER_API void cshader_result_free(cshader_result *result) {
  if (!result) return;
  if (result->source.data) CSHADER_FREE(result->source.data);
  if (result->reflection_json.data) CSHADER_FREE(result->reflection_json.data);
  if (result->error_message.data) CSHADER_FREE(result->error_message.data);
  memset(result, 0, sizeof(*result));
}

CSHADER_API const char *cshader_target_extension(cshader_target target) {
  switch (target) {
  case CSHADER_TARGET_VULKAN_HLSL:
    return "vulkan.hlsl";
  case CSHADER_TARGET_D3D12_HLSL:
    return "d3d12.hlsl";
  case CSHADER_TARGET_METAL:
    return "metal";
  default:
    return "";
  }
}

#ifndef CSHADER_NO_STDIO
static FILE *csh_stdio_open(const char *path, const char *mode) {
#if defined(_WIN32)
  FILE *file = 0;
  if (fopen_s(&file, path, mode) != 0) return 0;
  return file;
#else
  return fopen(path, mode);
#endif
}

CSHADER_API cshader_result cshader_compile_file(const char *source_path, cshader_target target) {
  FILE *file;
  long len_long;
  size_t len;
  char *buffer;
  size_t read_total;
  cshader_result result;
  cshader_string source;
  if (!source_path) return csh_result_error_cstr("source path is NULL");
  file = csh_stdio_open(source_path, "rb");
  if (!file) return csh_result_error_cstr("failed to open source file");
  if (fseek(file, 0, SEEK_END) != 0) {
    fclose(file);
    return csh_result_error_cstr("failed to seek source file");
  }
  len_long = ftell(file);
  if (len_long < 0) {
    fclose(file);
    return csh_result_error_cstr("failed to measure source file");
  }
  if (fseek(file, 0, SEEK_SET) != 0) {
    fclose(file);
    return csh_result_error_cstr("failed to rewind source file");
  }
  len = (size_t)len_long;
  buffer = (char *)CSHADER_MALLOC(len + 1u);
  if (!buffer) {
    fclose(file);
    return csh_result_error_cstr("out of memory while reading source file");
  }
  read_total = fread(buffer, 1, len, file);
  fclose(file);
  if (read_total != len) {
    CSHADER_FREE(buffer);
    return csh_result_error_cstr("failed to read entire source file");
  }
  buffer[len] = '\0';
  source.data = buffer;
  source.size = len;
  result = cshader_compile(source, target);
  CSHADER_FREE(buffer);
  return result;
}

CSHADER_API int cshader_write_file(const char *path, cshader_string text) {
  FILE *file;
  size_t written;
  if (!path) return 0;
  file = csh_stdio_open(path, "wb");
  if (!file) return 0;
  written = fwrite(text.data, 1, text.size, file);
  fclose(file);
  return written == text.size;
}
#endif

#endif /* CSHADER_IMPLEMENTATION */
