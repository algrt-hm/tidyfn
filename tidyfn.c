#include <ctype.h>   // ctype.h for character type functions (isupper, isdigit, tolower, isascii)
#include <dirent.h>  // dirent.h for reading directory
#include <errno.h>   // errno for error reporting on explicit file args
#include <limits.h>  // PATH_MAX
#include <stdbool.h> // stdbool.h for the bool type
#include <stdio.h>   // stdio.h for input/output (printf)
#include <stdlib.h>  // stdlib.h for memory allocation (malloc, free)
#include <string.h>  // string.h for string manipulation (strlen, strcpy, strchr, etc.)
#include <strings.h> // strings.h for strcasecmp
#include <sys/stat.h>
#include <time.h>   // time, to seed the stats-mode sampler
#include <unistd.h> // getcwd (POSIX)

#include "tidyfn.h"

// Global constant equivalent to Python's KEY_NON_ALPHANUMERIC
const char *KEY_NON_ALPHANUMERIC = " .-_";

// Names that are conventionally UPPERCASE and must never be lowercased.
// VIDEO_TS/AUDIO_TS are the structure directories of a DVD-Video disc; players
// and ripping tools look them up by exact uppercase name.
static const char *CAPS_EXCEPTIONS[] = {"README.md", "CLAUDE.md", "AGENTS.md", "VIDEO_TS", "AUDIO_TS"};

static bool is_caps_exception(const char *s) {
  for (size_t i = 0; i < sizeof(CAPS_EXCEPTIONS) / sizeof(CAPS_EXCEPTIONS[0]); i++) {
    if (strcmp(s, CAPS_EXCEPTIONS[i]) == 0)
      return true;
  }
  return false;
}

// Uppercase camera-file extensions: names like IMG_1234.JPG, IMG_0687.HEIC,
// IMG_O0631.AAE or TALGE0042.MOV are canonical camera-generated identifiers,
// so the mostly-caps lowercase rule must leave them alone. Likewise the
// DVD-Video extensions .VOB/.IFO/.BUP: names like VIDEO_TS.VOB or VTS_01_1.IFO
// are mandated by the DVD spec and players resolve them case-sensitively.
static const char *CAPS_EXT_EXCEPTIONS[] = {".JPG", ".HEIC", ".AAE", ".MOV", ".VOB", ".IFO", ".BUP"};

static bool has_caps_ext_exception(const char *s) {
  size_t len = strlen(s);
  for (size_t i = 0; i < sizeof(CAPS_EXT_EXCEPTIONS) / sizeof(CAPS_EXT_EXCEPTIONS[0]); i++) {
    size_t ext_len = strlen(CAPS_EXT_EXCEPTIONS[i]);
    if (len >= ext_len && strcmp(s + len - ext_len, CAPS_EXT_EXCEPTIONS[i]) == 0)
      return true;
  }
  return false;
}

// Excel owner/lock files ('~$Report.xlsx') are transient files Office creates
// alongside an open workbook. Stripping the '~$' prefix would make the name
// collide with the real workbook, so they are left untouched.
static bool is_excel_lockfile(const char *s) {
  if (s[0] != '~')
    return false;
  const char *last_dot = strrchr(s, '.');
  if (!last_dot)
    return false;
  for (const char *p = last_dot + 1; p[0] && p[1] && p[2]; p++) {
    if (tolower((unsigned char)p[0]) == 'x' && tolower((unsigned char)p[1]) == 'l' &&
        tolower((unsigned char)p[2]) == 's')
      return true;
  }
  return false;
}

// Markers that start a compound extension (e.g. archive.tar.gz, bootstrap.min.css)
// whose inner dot must be preserved
static const char *COMPOUND_EXT_MARKERS[] = {".tar.", ".min."};

/**
 * @brief Find the start of a compound extension like '.tar.gz' or '.min.css'.
 * @return Pointer into s at the marker, or NULL if none present.
 */
static const char *compound_extension(const char *s) {
  for (size_t i = 0; i < sizeof(COMPOUND_EXT_MARKERS) / sizeof(COMPOUND_EXT_MARKERS[0]); i++) {
    const char *p = strstr(s, COMPOUND_EXT_MARKERS[i]);
    if (p)
      return p;
  }
  return NULL;
}

/**
 * @brief Check if the string contains only ASCII characters.
 */
bool is_ascii(const char *s) {
  while (*s) {
    if ((unsigned char)*s >= 128) {
      return false;
    }
    s++;
  }
  return true;
}

/**
 * @brief Calculate the proportion of uppercase letters in a string.
 */
float proportion_block_caps(const char *s) {
  size_t len = strlen(s);
  if (len == 0) {
    return 0.0f;
  }
  int upper_count = 0;
  for (size_t i = 0; i < len; i++) {
    if (isupper((unsigned char)s[i])) {
      upper_count++;
    }
  }
  return (float)upper_count / len;
}

/**
 * @brief Handle special characters before the last dot. If a char from
 * KEY_NON_ALPHANUMERIC is before the last dot, it's removed.
 * @return A new dynamically allocated string. Caller must free.
 */
char *handle_before_dot(const char *s) {
  char *last_dot = strrchr(s, '.');
  if (last_dot == NULL || last_dot == s) {
    return strdup(s); // No dot or dot is the first character
  }

  char char_before_dot = *(last_dot - 1);
  if (strchr(KEY_NON_ALPHANUMERIC, char_before_dot) != NULL) {
    size_t len = strlen(s);
    char *result = malloc(len); // len is enough because one char is removed
    if (!result)
      return NULL;

    size_t idx_before_dot = (last_dot - 1) - s;
    // Copy part before the character
    strncpy(result, s, idx_before_dot);
    // Copy part from the dot onwards
    strcpy(result + idx_before_dot, last_dot);

    return result;
  }

  return strdup(s);
}

/**
 * @brief Replaces all '.' characters with '_' except for the last one.
 * @return A new dynamically allocated string. Caller must free.
 */
char *remove_all_but_last_dot(const char *s) {
  char *result = strdup(s);
  if (!result)
    return NULL;

  char *last_dot = strrchr(result, '.');
  if (last_dot == NULL) {
    return result; // No dots, return copy of original
  }

  // If we see a compound extension ('.tar.', '.min.') in the string we only
  // replace up to the penultimate dot, not the final one
  bool compound_in_str = (compound_extension(s) != NULL);

  if (compound_in_str) {
    char *penultimate_dot = NULL;

    for (char *p = result; p < last_dot; p++) {
      if (*p == '.') {
        penultimate_dot = p;
      }
    }

    if (penultimate_dot != NULL) {
      last_dot = penultimate_dot;
    }
  }

  // Iterate up to the last dot and replace any other dots
  for (char *p = result; p < last_dot; p++) {
    if (*p == '.') {
      *p = '_';
    }
  }
  return result;
}

/**
 * @brief Core sanitisation function.
 * @return A new dynamically allocated string. Caller must free.
 */
char *sanitise_core(const char *s) {
  size_t len = strlen(s);
  char *temp = malloc(len + 1);
  if (!temp)
    return NULL;

  // 1. Keep only alphanumeric, ASCII letters, and KEY_NON_ALPHANUMERIC chars
  int k = 0;
  for (size_t i = 0; i < len; i++) {
    char c = s[i];
    if (isdigit(c) || ((unsigned char)c < 128 && isalpha((unsigned char)c)) || strchr(KEY_NON_ALPHANUMERIC, c)) {
      temp[k++] = c;
    }
  }
  temp[k] = '\0';

  // 2. Convert to lowercase if mostly caps (except README.md, CLAUDE.md, AGENTS.md
  //    and camera files ending in .JPG/.HEIC/.AAE/.MOV)
  if (!is_caps_exception(temp) && !has_caps_ext_exception(temp) && proportion_block_caps(temp) > 0.5) {
    for (int i = 0; temp[i]; i++) {
      temp[i] = tolower((unsigned char)temp[i]);
    }
  }

  // 3. Replace spaces with underscores
  for (int i = 0; temp[i]; i++) {
    if (temp[i] == ' ') {
      temp[i] = '_';
    }
  }

  // 4. Remove double special characters, but protect extension dot(s)
  //    Find where the extension starts so we never collapse those dots.
  const char *ext_start = compound_extension(temp);
  if (ext_start == NULL) {
    ext_start = strrchr(temp, '.');
  }

  char *result = malloc(strlen(temp) + 1);
  if (!result) {
    free(temp);
    return NULL;
  }
  int j = 0;
  if (strlen(temp) > 0) {
    result[j++] = temp[0];
    for (size_t i = 1; i < strlen(temp); i++) {
      bool is_special_current = strchr(KEY_NON_ALPHANUMERIC, temp[i]);
      bool is_special_prev = strchr(KEY_NON_ALPHANUMERIC, result[j - 1]);
      if (is_special_current && is_special_prev) {
        // Never collapse a dot that is part of the file extension
        if (temp[i] != '.' || ext_start == NULL || &temp[i] < ext_start) {
          continue; // collapse
        }
      }
      result[j++] = temp[i];
    }
  }
  result[j] = '\0';
  free(temp); // free intermediate buffer

  // 5. Trim leading/trailing special characters
  char *start = result;
  while (*start && strchr(KEY_NON_ALPHANUMERIC, *start)) {
    start++;
  }

  char *end = result + strlen(result) - 1;
  while (end >= start && strchr(KEY_NON_ALPHANUMERIC, *end)) {
    *end = '\0';
    end--;
  }

  // Move the trimmed string to the beginning of the buffer if needed
  if (start != result) {
    memmove(result, start, strlen(start) + 1);
  }

  return result;
}

/**
 * @brief Decode one UTF-8 sequence starting at s and store the codepoint in *cp.
 * @return Number of bytes consumed (1-4); an invalid lead byte is consumed
 *         alone with *cp set to 0.
 */
static size_t utf8_decode(const unsigned char *s, unsigned int *cp) {
  if (s[0] < 0x80) {
    *cp = s[0];
    return 1;
  }
  if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
    *cp = ((unsigned int)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
    return 2;
  }
  if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
    *cp = ((unsigned int)(s[0] & 0x0F) << 12) | ((unsigned int)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    return 3;
  }
  if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
    *cp = ((unsigned int)(s[0] & 0x07) << 18) | ((unsigned int)(s[1] & 0x3F) << 12) |
          ((unsigned int)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    return 4;
  }
  *cp = 0;
  return 1;
}

/**
 * @brief Check whether the string contains any Chinese, Japanese or Korean
 *        letters (Han ideographs, kana, hangul). CJK punctuation and
 *        fullwidth symbols do not count: stripping those is harmless, but
 *        stripping CJK letters destroys the name's meaning.
 */
bool contains_cjk(const char *s) {
  const unsigned char *p = (const unsigned char *)s;
  while (*p) {
    unsigned int cp;
    p += utf8_decode(p, &cp);
    if ((cp >= 0x1100 && cp <= 0x11FF) ||  // Hangul Jamo
        (cp >= 0x3040 && cp <= 0x30FF) ||  // Hiragana + Katakana
        (cp >= 0x3400 && cp <= 0x4DBF) ||  // CJK Extension A
        (cp >= 0x4E00 && cp <= 0x9FFF) ||  // CJK Unified Ideographs
        (cp >= 0xAC00 && cp <= 0xD7AF) ||  // Hangul Syllables
        (cp >= 0xF900 && cp <= 0xFAFF) ||  // CJK Compatibility Ideographs
        (cp >= 0x20000 && cp <= 0x2FA1F))  // CJK Extensions B+, Supplement
      return true;
  }
  return false;
}

/**
 * @brief Full sanitisation pipeline.
 * @return A new dynamically allocated string. Caller must free.
 */
char *sanitise(const char *s) {
  // Names written in CJK scripts would lose their meaning entirely if
  // non-ASCII were stripped (e.g. a Chinese book title reduced to just its
  // year), so they are left untouched.
  if (contains_cjk(s))
    return strdup(s);

  // Excel lock files keep their '~$' prefix: sanitising it away would
  // collide with the workbook the lock file belongs to.
  if (is_excel_lockfile(s))
    return strdup(s);

  // Pre-process: replace @ with 'at' and & with 'and' to preserve meaning
  char *s0a = replace_substring(s, "@", "at");
  char *s0b = replace_substring(s0a, "&", "and");
  free(s0a);

  char *s1 = sanitise_core(s0b);
  free(s0b);
  char *s2 = handle_before_dot(s1);
  char *s3 = remove_all_but_last_dot(s2);

  free(s1);
  free(s2);
  return s3;
}

/**
 * @brief Escapes characters that are special to the shell inside double quotes.
 *
 * '!' is only special during interactive history expansion, and '\!' inside
 * double quotes keeps its backslash when run from a script — so escape it
 * only when escape_bang is set (i.e. output is a terminal, destined for
 * copy-paste into an interactive shell), not when writing to a pipe or file.
 *
 * @return A new dynamically allocated string. Caller must free.
 */
char *escape_for_shell(const char *s, bool escape_bang) {
  size_t len = strlen(s);
  size_t escaped_len = len;

  // First pass: count how many characters need escaping
  for (size_t i = 0; i < len; i++) {
    if ((s[i] == '!' && escape_bang) || s[i] == '$' || s[i] == '"' || s[i] == '\\' || s[i] == '`') {
      escaped_len++;
    }
  }

  char *result = malloc(escaped_len + 1);
  if (!result)
    return NULL;

  // Second pass: build the new string
  size_t j = 0;
  for (size_t i = 0; i < len; i++) {
    if ((s[i] == '!' && escape_bang) || s[i] == '$' || s[i] == '"' || s[i] == '\\' || s[i] == '`') {
      result[j++] = '\\';
    }
    result[j++] = s[i];
  }
  result[j] = '\0';

  return result;
}

/**
 * @brief Replaces all occurrences of a substring with another.
 * @return A new dynamically allocated string. Caller must free.
 */
char *replace_substring(const char *str, const char *old, const char *new_sub) {
  char *result;
  int i, cnt = 0;
  int new_len = strlen(new_sub);
  int old_len = strlen(old);

  // Count the number of occurrences of old substring
  for (i = 0; str[i] != '\0'; i++) {
    if (strstr(&str[i], old) == &str[i]) {
      cnt++;
      i += old_len - 1;
    }
  }

  // Allocate memory for the new string
  result = (char *)malloc(i + cnt * (new_len - old_len) + 1);
  if (!result)
    return NULL;

  i = 0;
  char *p = (char *)str;
  while (*p) {
    // If substring matches, copy new_sub
    if (strstr(p, old) == p) {
      strcpy(&result[i], new_sub);
      i += new_len;
      p += old_len;
    } else {
      result[i++] = *p++;
    }
  }

  result[i] = '\0';
  return result;
}

/**
 * @brief Sanitise a directory name: run sanitise(), replace dots with
 * underscores, and re-insert any parentheses from the original name.
 * @return A new dynamically allocated string. Caller must free.
 */
char *sanitise_dirname(const char *original) {
  // CJK names are left untouched, same as for files
  if (contains_cjk(original))
    return strdup(original);

  // Strip parens from the original before sanitising
  size_t len = strlen(original);
  char *no_parens = malloc(len + 1);
  if (!no_parens)
    return strdup(original);
  size_t j = 0;
  for (size_t i = 0; i < len; i++) {
    if (original[i] != '(' && original[i] != ')')
      no_parens[j++] = original[i];
  }
  no_parens[j] = '\0';

  char *sanitised = sanitise(no_parens);
  free(no_parens);

  // Directories don't have file extensions, so replace all dots with underscores
  for (char *p = sanitised; *p; p++) {
    if (*p == '.')
      *p = '_';
  }

  // Re-insert parens at their original relative positions.
  // sanitise only removes/transforms characters, never reorders, so we can
  // walk both strings in order: emit parens from the original, and advance
  // through the sanitised output for everything else.
  size_t san_len = strlen(sanitised);
  size_t paren_count = 0;
  for (size_t i = 0; i < len; i++) {
    if (original[i] == '(' || original[i] == ')')
      paren_count++;
  }
  char *result = malloc(san_len + paren_count + 1);
  if (!result) {
    free(sanitised);
    return strdup(original);
  }

  size_t si = 0; // index into sanitised
  size_t ri = 0; // index into result
  for (size_t oi = 0; oi < len; oi++) {
    if (original[oi] == '(' || original[oi] == ')') {
      result[ri++] = original[oi];
    } else if (si < san_len) {
      result[ri++] = sanitised[si++];
    }
  }
  // Emit any remaining sanitised chars
  while (si < san_len) {
    result[ri++] = sanitised[si++];
  }
  result[ri] = '\0';

  free(sanitised);
  return result;
}

// --- Collision detection helpers ---

#define NAMESET_INIT_CAP 64

void nameset_init(NameSet *ns) {
  ns->entries = malloc(NAMESET_INIT_CAP * sizeof(char *));
  if (!ns->entries) {
    fprintf(stderr, "Out of memory\n");
    exit(1);
  }
  ns->count = 0;
  ns->capacity = NAMESET_INIT_CAP;
}

void nameset_free(NameSet *ns) {
  for (size_t i = 0; i < ns->count; i++)
    free(ns->entries[i]);
  free(ns->entries);
}

bool nameset_contains(const NameSet *ns, const char *name) {
  for (size_t i = 0; i < ns->count; i++) {
    if (strcmp(ns->entries[i], name) == 0)
      return true;
  }
  return false;
}

void nameset_add(NameSet *ns, const char *name) {
  if (ns->count >= ns->capacity) {
    ns->capacity *= 2;
    char **tmp = realloc(ns->entries, ns->capacity * sizeof(char *));
    if (!tmp) {
      fprintf(stderr, "Out of memory\n");
      exit(1);
    }
    ns->entries = tmp;
  }
  ns->entries[ns->count++] = strdup(name);
}

/**
 * @brief If name is already in claimed, append _2, _3, ... until unique.
 *        For files, the suffix is inserted before the extension
 *        (before '.tar.' for compound extensions like .tar.gz).
 * @return A new dynamically allocated string. Caller must free.
 */
char *resolve_collision(NameSet *claimed, const char *name, bool is_file) {
  if (!nameset_contains(claimed, name))
    return strdup(name);

  char buf[PATH_MAX];
  for (int n = 2;; n++) {
    if (is_file) {
      const char *dot = compound_extension(name);
      if (!dot)
        dot = strrchr(name, '.');
      if (dot) {
        snprintf(buf, sizeof(buf), "%.*s_%d%s", (int)(dot - name), name, n, dot);
      } else {
        snprintf(buf, sizeof(buf), "%s_%d", name, n);
      }
    } else {
      snprintf(buf, sizeof(buf), "%s_%d", name, n);
    }
    if (!nameset_contains(claimed, buf))
      return strdup(buf);
  }
}

#ifndef TESTING

/**
 * @brief Print usage information.
 */
static void print_usage(FILE *stream, const char *prog_name) {
  const char *usage =
      "Usage: %s [-r] [--] [file ...]\n"
      "       %s -s | --stats\n"
      "\n"
      "Scans the current directory (or only the specified files) and prints safe rename commands.\n"
      "It does not modify files itself; it only prints shell 'mv' commands that you can review and run.\n"
      "\n"
      "Options:\n"
      "  -r            Recurse into subdirectories (or into specified directory arguments)\n"
      "  -s, --stats   Stats mode: for each folder one level down, print how many renames\n"
      "                a recursive run (-r) would make inside it, plus up to 10 randomly\n"
      "                sampled renames. Useful from the top of a large drive. Scanning of a\n"
      "                folder stops after 1000 renames (reported as '1000+') so one huge\n"
      "                folder does not stall the survey.\n"
      "  -h, --help    Show this help message\n"
      "\n"
      "Output format:\n"
      "  mv <original file name> <sanitised file name>\n"
      "  Special shell characters '$', '\"', '\\' and '`' in the original file name are escaped.\n"
      "  '!' is escaped only when output goes to a terminal (for interactive copy-paste);\n"
      "  when piped or redirected to a script, '!' is left alone.\n"
      "\n"
      "How file names are sanitised:\n"
      "  - Replaces '@' with 'at' and '&' with 'and'\n"
      "  - Keeps letters, numbers, space, '.', '-' and '_'\n"
      "  - Converts mostly-UPPERCASE names to lowercase (except 'README.md', 'CLAUDE.md', 'AGENTS.md',\n"
      "    the DVD structure directories 'VIDEO_TS' and 'AUDIO_TS', camera files ending in '.JPG',\n"
      "    '.HEIC', '.AAE' or '.MOV', and DVD-Video files ending in '.VOB', '.IFO' or '.BUP')\n"
      "  - Leaves Excel lock files (starting with '~' with 'xls' in the extension) untouched\n"
      "  - Replaces spaces with underscores\n"
      "  - Collapses repeated special characters (space/dot/dash/underscore)\n"
      "  - Trims leading and trailing special characters\n"
      "  - Removes a separator before the final '.' (e.g., 'name_.txt' -> 'name.txt')\n"
      "  - Replaces all dots except the last one with underscores (exception for compound\n"
      "    extensions like filename.tar.gz and bootstrap.min.css)\n"
      "  - Detects collisions: if two files would get the same name, appends _2, _3, etc.\n"
      "\n"
      "Library/dependency directories (node_modules, __pycache__, venv, virtualenv, env,\n"
      "site-packages, vendor) and hidden entries are skipped entirely:\n"
      "never renamed and never recursed into.\n"
      "\n"
      "Also left untouched: names containing Chinese/Japanese/Korean characters (stripping\n"
      "them would destroy the name), Windows 'Zone.Identifier' artifact files, and DVD rip\n"
      "root folders (directories that directly contain a VIDEO_TS subdirectory, whose name\n"
      "is the disc's volume label).\n"
      "\n";

  fprintf(stream, usage, prog_name, prog_name);
}

// --- Library/dependency directory exclusion ---

// Directory names that hold tool-managed library code rather than user files.
// Renaming anything inside these would break the tooling that owns them, so
// they are skipped entirely: not renamed, not recursed into. Hidden ones
// (.git, .venv, .tox, ...) are already covered by the dot-prefix skip.
static const char *EXCLUDED_DIRS[] = {
    "node_modules", "__pycache__", "venv", "virtualenv", "env", "site-packages", "vendor",
};

static bool is_excluded_dir(const char *name) {
  for (size_t i = 0; i < sizeof(EXCLUDED_DIRS) / sizeof(EXCLUDED_DIRS[0]); i++) {
    if (strcmp(name, EXCLUDED_DIRS[i]) == 0)
      return true;
  }
  return false;
}

/**
 * @brief Check whether path/name is the root of a DVD-Video rip, i.e. a
 *        directory that directly contains a VIDEO_TS subdirectory. Its name is
 *        the disc's volume label (conventionally uppercase, e.g. MY_GREAT_DVD),
 *        which tools use to identify the disc, so it must be kept verbatim.
 *        Contents are still recursed into: the DVD structure inside is
 *        protected by the VIDEO_TS/.VOB/.IFO/.BUP caps exceptions instead.
 */
static bool is_dvd_volume_dir(const char *path, const char *name) {
  char video_ts[PATH_MAX];
  snprintf(video_ts, sizeof(video_ts), "%s/%s/VIDEO_TS", path, name);
  struct stat st;
  return stat(video_ts, &st) == 0 && S_ISDIR(st.st_mode);
}

/**
 * @brief Emit a mv command. For case-only renames (e.g. LICENSE.md -> license.md),
 *        uses a two-step rename via a temp name to avoid prompts on case-insensitive
 *        filesystems (macOS APFS).
 */
static void emit_mv(const char *old_prefixed, const char *new_prefixed, const char *old_name, const char *new_name) {
  // '!' only needs escaping for interactive copy-paste; when output is piped
  // or redirected to a script, '\!' would survive as a literal backslash.
  static int out_is_tty = -1;
  if (out_is_tty < 0)
    out_is_tty = isatty(fileno(stdout));

  char *old_escaped = escape_for_shell(old_prefixed, out_is_tty);
  char *new_escaped = escape_for_shell(new_prefixed, out_is_tty);
  // Guard leading '-' so mv does not interpret the source filename as an option.
  const char *mv_cmd = (old_prefixed[0] == '-') ? "mv --" : "mv";

  if (strcasecmp(old_name, new_name) == 0) {
    char tmp_path[PATH_MAX];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tidyfn_tmp", old_prefixed);
    char *tmp_escaped = escape_for_shell(tmp_path, out_is_tty);
    printf("%s \"%s\" \"%s\" && %s \"%s\" \"%s\"\n", mv_cmd, old_escaped, tmp_escaped, mv_cmd, tmp_escaped, new_escaped);
    free(tmp_escaped);
  } else {
    printf("%s \"%s\" \"%s\"\n", mv_cmd, old_escaped, new_escaped);
  }

  free(old_escaped);
  free(new_escaped);
}

// --- Stats mode rename collection ---

#define STATS_SAMPLE_MAX 10

// Stats mode is a survey, not an inventory: once a top-level folder has this
// many renames the answer is already "a lot", so its scan is cut short and the
// count is reported with a '+' suffix.
#define STATS_RENAME_CAP 1000

// Accumulates renames for one top-level folder in stats mode: a total count
// plus a uniform random sample of the renames (reservoir sampling), so huge
// folders can be summarised without holding every rename in memory.
typedef struct {
  int count;                       // total renames recorded so far
  char *samples[STATS_SAMPLE_MAX]; // reservoir of "old -> new" lines
  int sample_count;
} RenameStats;

static void stats_record(RenameStats *stats, const char *old_prefixed, const char *new_prefixed) {
  char line[2 * PATH_MAX + 8];
  snprintf(line, sizeof(line), "%s -> %s", old_prefixed, new_prefixed);

  if (stats->sample_count < STATS_SAMPLE_MAX) {
    stats->samples[stats->sample_count++] = strdup(line);
  } else {
    // Reservoir sampling: the i-th rename (0-based) replaces a random slot
    // with probability STATS_SAMPLE_MAX / (i + 1)
    int j = rand() % (stats->count + 1);
    if (j < STATS_SAMPLE_MAX) {
      free(stats->samples[j]);
      stats->samples[j] = strdup(line);
    }
  }
  stats->count++;
}

static void stats_free(RenameStats *stats) {
  for (int i = 0; i < stats->sample_count; i++)
    free(stats->samples[i]);
}

// --- Directory entry collection ---

static bool has_control_char(const char *s) {
  for (const char *p = s; *p; p++) {
    if ((unsigned char)*p < 0x20)
      return true;
  }
  return false;
}

typedef struct {
  char *name;
  bool is_dir;
} DirEntry;

/**
 * @brief Scan a directory for files to rename.
 * If recursive is true, descend into subdirectories.
 * prefix is prepended to filenames in the output (e.g. "subdir/").
 *
 * Uses a two-pass approach: first collects all entries and computes
 * sanitised names, then detects collisions before emitting mv commands.
 *
 * If stats is non-NULL (stats mode), renames are recorded there instead of
 * being printed as mv commands.
 */
static void scan_directory(const char *path, bool recursive, const char *prefix, int *looked_at, int *renamable,
                           int *dirs_renamable, RenameStats *stats) {
  // In stats mode, stop descending once the current top-level folder has hit
  // the rename cap — scanning further can only make a huge number bigger.
  if (stats && stats->count >= STATS_RENAME_CAP)
    return;

  DIR *d = opendir(path);
  if (d == NULL) {
    fprintf(stderr, "Could not open directory: %s\n", path);
    return;
  }

  // Phase 1: Read all directory entries
  DirEntry *entries = NULL;
  size_t entry_count = 0;
  size_t entry_cap = 0;

  struct dirent *dir;
  while ((dir = readdir(d)) != NULL) {
    if (dir->d_name[0] == '.')
      continue;

    // Windows Zone.Identifier artifacts (NTFS alternate data streams that
    // materialise as separate files on non-NTFS filesystems, e.g.
    // "report.pdf:Zone.Identifier") are junk metadata: never renamed.
    if (strstr(dir->d_name, "Zone.Identifier") != NULL)
      continue;

    char full_path[PATH_MAX];
    snprintf(full_path, sizeof(full_path), "%s/%s", path, dir->d_name);

    struct stat path_stat;
    if (lstat(full_path, &path_stat) != 0)
      continue;
    if (!S_ISDIR(path_stat.st_mode) && !S_ISREG(path_stat.st_mode))
      continue;

    // Skip filenames containing control characters (newline, carriage return, tab, etc.) —
    // they break the generated mv commands, since a control byte embedded in the quoted
    // source name gets mangled when the output is copy-pasted back into a shell. The common
    // case is the macOS custom-folder-icon file, literally named "Icon\r" (trailing CR).
    if (has_control_char(dir->d_name)) {
      fprintf(stderr, "Warning: skipping entry with control character in name: %s/%s\n", path, dir->d_name);
      continue;
    }

    if (entry_count >= entry_cap) {
      entry_cap = entry_cap ? entry_cap * 2 : 32;
      DirEntry *tmp = realloc(entries, entry_cap * sizeof(DirEntry));
      if (!tmp) {
        fprintf(stderr, "Out of memory\n");
        for (size_t j = 0; j < entry_count; j++)
          free(entries[j].name);
        free(entries);
        return;
      }
      entries = tmp;
    }
    entries[entry_count].name = strdup(dir->d_name);
    entries[entry_count].is_dir = S_ISDIR(path_stat.st_mode);
    entry_count++;
  }
  closedir(d);

  // Phase 2: Recurse into subdirectories (depth-first, before renaming)
  if (recursive) {
    for (size_t i = 0; i < entry_count; i++) {
      if (!entries[i].is_dir || is_excluded_dir(entries[i].name))
        continue;
      char full_path[PATH_MAX];
      snprintf(full_path, sizeof(full_path), "%s/%s", path, entries[i].name);
      char new_prefix[PATH_MAX];
      snprintf(new_prefix, sizeof(new_prefix), "%s%s/", prefix, entries[i].name);
      scan_directory(full_path, recursive, new_prefix, looked_at, renamable, dirs_renamable, stats);
    }
  }

  // Phase 3: Compute sanitised names and build the claimed-names set
  NameSet claimed;
  nameset_init(&claimed);

  char **sanitised = calloc(entry_count, sizeof(char *));

  for (size_t i = 0; i < entry_count; i++) {
    if (entries[i].is_dir) {
      // Excluded library dirs and DVD volume roots keep their name verbatim:
      // name == sanitised means no mv is emitted, while the name still claims
      // its slot in the collision set.
      sanitised[i] = (recursive && !is_excluded_dir(entries[i].name) && !is_dvd_volume_dir(path, entries[i].name))
                         ? sanitise_dirname(entries[i].name)
                         : strdup(entries[i].name);
    } else {
      sanitised[i] = sanitise(entries[i].name);
      (*looked_at)++;
    }

    // Names that won't change are immediately claimed
    if (strcmp(entries[i].name, sanitised[i]) == 0) {
      nameset_add(&claimed, entries[i].name);
    }
  }

  // Phase 4: Emit mv commands — files first, then directories
  for (size_t i = 0; i < entry_count; i++) {
    // The cap must also cut short a single huge flat directory, not just recursion
    if (stats && stats->count >= STATS_RENAME_CAP)
      break;
    if (entries[i].is_dir)
      continue;
    if (strcmp(entries[i].name, sanitised[i]) == 0)
      continue;

    char *target = resolve_collision(&claimed, sanitised[i], true);
    nameset_add(&claimed, target);

    if (!stats && strcmp(sanitised[i], target) != 0) {
      fprintf(stderr, "Warning: collision avoided: '%s' -> '%s' (instead of '%s')\n", entries[i].name, target,
              sanitised[i]);
    }

    char old_prefixed[PATH_MAX], new_prefixed[PATH_MAX];
    snprintf(old_prefixed, sizeof(old_prefixed), "%s%s", prefix, entries[i].name);
    snprintf(new_prefixed, sizeof(new_prefixed), "%s%s", prefix, target);
    if (stats) {
      stats_record(stats, old_prefixed, new_prefixed);
    } else {
      emit_mv(old_prefixed, new_prefixed, entries[i].name, target);
    }
    (*renamable)++;
    free(target);
  }

  if (recursive) {
    for (size_t i = 0; i < entry_count; i++) {
      if (stats && stats->count >= STATS_RENAME_CAP)
        break;
      if (!entries[i].is_dir)
        continue;
      if (strcmp(entries[i].name, sanitised[i]) == 0)
        continue;

      char *target = resolve_collision(&claimed, sanitised[i], false);
      nameset_add(&claimed, target);

      if (!stats && strcmp(sanitised[i], target) != 0) {
        fprintf(stderr, "Warning: collision avoided: '%s' -> '%s' (instead of '%s')\n", entries[i].name, target,
                sanitised[i]);
      }

      char old_prefixed[PATH_MAX], new_prefixed[PATH_MAX];
      snprintf(old_prefixed, sizeof(old_prefixed), "%s%s", prefix, entries[i].name);
      snprintf(new_prefixed, sizeof(new_prefixed), "%s%s", prefix, target);
      if (stats) {
        stats_record(stats, old_prefixed, new_prefixed);
      } else {
        emit_mv(old_prefixed, new_prefixed, entries[i].name, target);
      }
      (*dirs_renamable)++;
      free(target);
    }
  }

  // Cleanup
  nameset_free(&claimed);
  for (size_t i = 0; i < entry_count; i++) {
    free(entries[i].name);
    free(sanitised[i]);
  }
  free(entries);
  free(sanitised);
}

static int compare_names(const void *a, const void *b) { return strcmp(*(const char **)a, *(const char **)b); }

/**
 * @brief Stats mode: for each folder one level down, report how many renames
 *        a recursive run (-r) would produce inside it, plus a random sample
 *        of up to STATS_SAMPLE_MAX of those renames. Intended for a quick
 *        survey from the top of a large drive (e.g. an NFS mount).
 */
static int run_stats(void) {
  DIR *d = opendir(".");
  if (d == NULL) {
    fprintf(stderr, "Could not open current directory\n");
    return 1;
  }

  // Collect top-level directory names, applying the usual skips
  char **dirs = NULL;
  size_t dir_count = 0, dir_cap = 0;
  struct dirent *dir;
  while ((dir = readdir(d)) != NULL) {
    if (dir->d_name[0] == '.' || is_excluded_dir(dir->d_name))
      continue;
    struct stat path_stat;
    if (lstat(dir->d_name, &path_stat) != 0 || !S_ISDIR(path_stat.st_mode))
      continue;
    if (dir_count >= dir_cap) {
      dir_cap = dir_cap ? dir_cap * 2 : 32;
      char **tmp = realloc(dirs, dir_cap * sizeof(char *));
      if (!tmp) {
        fprintf(stderr, "Out of memory\n");
        exit(1);
      }
      dirs = tmp;
    }
    dirs[dir_count++] = strdup(dir->d_name);
  }
  closedir(d);

  if (dir_count == 0) {
    fprintf(stderr, "No subdirectories found in the working directory\n");
    free(dirs);
    return 0;
  }

  qsort(dirs, dir_count, sizeof(char *), compare_names);
  srand((unsigned)time(NULL));

  for (size_t i = 0; i < dir_count; i++) {
    RenameStats stats = {0};
    int looked_at = 0, renamable = 0, dirs_renamable = 0;

    char prefix[PATH_MAX];
    snprintf(prefix, sizeof(prefix), "%s/", dirs[i]);
    scan_directory(dirs[i], true, prefix, &looked_at, &renamable, &dirs_renamable, &stats);

    if (stats.count >= STATS_RENAME_CAP) {
      printf("%s: %d+ renames (scan cut short)\n", dirs[i], stats.count);
    } else {
      printf("%s: %d rename%s\n", dirs[i], stats.count, stats.count == 1 ? "" : "s");
    }
    for (int s = 0; s < stats.sample_count; s++) {
      printf("  %s\n", stats.samples[s]);
    }

    stats_free(&stats);
    free(dirs[i]);
  }
  free(dirs);
  return 0;
}

// --- Explicit filename/path argument handling ---

typedef struct {
  char *path;       // cleaned path (trailing slashes stripped)
  char *parent_dir; // directory containing the entry (for opendir / collision check)
  char *prefix;     // prefix to prepend in mv output ("" or "dir/")
  char *basename;   // entry name within parent_dir
  char *sanitised;  // computed sanitised basename (NULL for special dirs)
  char *real;       // realpath() of the entry, for containment and depth ordering
  size_t arg_index; // original position, to keep output order stable
  dev_t dev;        // entry's own (dev, ino)
  ino_t ino;
  dev_t parent_dev; // parent_dir's (dev, ino)
  ino_t parent_ino;
  bool is_dir;
  bool is_special_dir; // ".", "..", or "/" — recurse only, never rename itself
  bool dropped;        // covered by another directory argument under -r
} ArgItem;

typedef struct {
  dev_t dev;
  ino_t ino;
  NameSet claimed;
  bool unreadable; // opendir failed: collisions cannot be checked, emit nothing
} DirClaimed;

/**
 * @brief Split a cleaned path (no trailing slash unless "/") into parent_dir,
 *        output prefix, and basename. Outputs are newly allocated strings.
 */
static void split_path(const char *path, char **parent_dir, char **prefix, char **basename) {
  const char *slash = strrchr(path, '/');
  if (slash == NULL) {
    *parent_dir = strdup(".");
    *prefix = strdup("");
    *basename = strdup(path);
    return;
  }

  size_t prefix_len = (size_t)(slash - path + 1);
  *prefix = malloc(prefix_len + 1);
  if (!*prefix) {
    fprintf(stderr, "Out of memory\n");
    exit(1);
  }
  memcpy(*prefix, path, prefix_len);
  (*prefix)[prefix_len] = '\0';

  // Trim trailing slashes from parent_dir, keeping "/" if all slashes
  size_t dir_len = (size_t)(slash - path);
  while (dir_len > 1 && path[dir_len - 1] == '/')
    dir_len--;
  if (dir_len == 0) {
    *parent_dir = strdup("/");
  } else {
    *parent_dir = malloc(dir_len + 1);
    if (!*parent_dir) {
      fprintf(stderr, "Out of memory\n");
      exit(1);
    }
    memcpy(*parent_dir, path, dir_len);
    (*parent_dir)[dir_len] = '\0';
  }

  *basename = strdup(slash + 1);
}

/**
 * @brief Find or initialise the claimed-names set for a parent directory,
 *        pre-populating it with every existing entry in that directory that is
 *        not being renamed to a different name by this invocation.
 */
static DirClaimed *get_or_init_dir_claimed(const char *prog_name, DirClaimed **dirs, size_t *dir_count, size_t *dir_cap,
                                           const ArgItem *item, const ArgItem *items, size_t item_count) {
  for (size_t i = 0; i < *dir_count; i++) {
    if ((*dirs)[i].dev == item->parent_dev && (*dirs)[i].ino == item->parent_ino)
      return &(*dirs)[i];
  }

  if (*dir_count >= *dir_cap) {
    *dir_cap = *dir_cap ? *dir_cap * 2 : 16;
    DirClaimed *tmp = realloc(*dirs, *dir_cap * sizeof(DirClaimed));
    if (!tmp) {
      fprintf(stderr, "Out of memory\n");
      exit(1);
    }
    *dirs = tmp;
  }

  DirClaimed *dc = &(*dirs)[(*dir_count)++];
  dc->dev = item->parent_dev;
  dc->ino = item->parent_ino;
  nameset_init(&dc->claimed);
  dc->unreadable = false;

  DIR *d = opendir(item->parent_dir);
  if (d == NULL) {
    fprintf(stderr, "%s: %s: cannot check for name collisions: %s\n", prog_name, item->parent_dir, strerror(errno));
    dc->unreadable = true;
    return dc;
  }

  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
      continue;

    // Entries that are in our target list and will actually be renamed do not
    // pre-claim their old name (mirrors scan_directory Phase 3, and allows
    // case-only renames).
    bool will_change = false;
    for (size_t j = 0; j < item_count; j++) {
      if (!items[j].is_special_dir && items[j].parent_dev == item->parent_dev &&
          items[j].parent_ino == item->parent_ino && strcmp(items[j].basename, ent->d_name) == 0 &&
          strcmp(items[j].basename, items[j].sanitised) != 0) {
        will_change = true;
        break;
      }
    }
    if (!will_change)
      nameset_add(&dc->claimed, ent->d_name);
  }
  closedir(d);

  return dc;
}

// True if real path `p` is strictly inside directory real path `dir`.
static bool real_path_is_under(const char *p, const char *dir) {
  if (strcmp(dir, "/") == 0)
    return p[0] == '/' && p[1] != '\0';
  size_t n = strlen(dir);
  return strncmp(p, dir, n) == 0 && p[n] == '/';
}

// Component depth of a canonical realpath (0 for "/", 1 for "/a", 2 for "/a/b", ...).
static size_t real_path_depth(const char *p) {
  if (strcmp(p, "/") == 0)
    return 0;
  size_t depth = 0;
  for (const char *c = p; *c; c++) {
    if (*c == '/')
      depth++;
  }
  return depth;
}

// Files first in argument order; then directories, deepest first (siblings keep
// argument order), so a child is always renamed before any ancestor directory.
static int compare_arg_items(const void *a, const void *b) {
  const ArgItem *x = a, *y = b;
  if (x->is_dir != y->is_dir)
    return x->is_dir ? 1 : -1;
  if (x->is_dir) {
    size_t dx = real_path_depth(x->real), dy = real_path_depth(y->real);
    if (dx != dy)
      return dx > dy ? -1 : 1;
  }
  return (x->arg_index > y->arg_index) - (x->arg_index < y->arg_index);
}

/**
 * @brief Process explicitly provided filename (and with -r, directory) arguments.
 * @return Exit status (0 on success, 1 if any argument could not be accessed).
 */
static int process_args(const char *prog_name, int file_argc, char **file_argv, bool recursive) {
  ArgItem *items = NULL;
  size_t item_count = 0;
  size_t item_cap = 0;
  bool had_error = false;
  bool skipped_unreadable = false;
  int looked_at = 0;
  int dirs_looked_at = 0;
  int renamable = 0;
  int dirs_renamable = 0;

  // Phase 0: Validate, filter, and deduplicate arguments
  for (int i = 0; i < file_argc; i++) {
    const char *raw_arg = file_argv[i];
    size_t len = strlen(raw_arg);
    while (len > 1 && raw_arg[len - 1] == '/')
      len--;

    char *clean_arg = malloc(len + 1);
    if (!clean_arg) {
      fprintf(stderr, "Out of memory\n");
      exit(1);
    }
    memcpy(clean_arg, raw_arg, len);
    clean_arg[len] = '\0';

    struct stat st;
    if (lstat(clean_arg, &st) != 0) {
      fprintf(stderr, "%s: %s: %s\n", prog_name, raw_arg, strerror(errno));
      free(clean_arg);
      had_error = true;
      continue;
    }

    if (has_control_char(clean_arg)) {
      fprintf(stderr, "Warning: skipping path with control character: %s\n", raw_arg);
      free(clean_arg);
      continue;
    }

    if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) {
      fprintf(stderr, "Warning: skipping non-regular file: %s\n", raw_arg);
      free(clean_arg);
      continue;
    }

    bool is_dir = S_ISDIR(st.st_mode);

    char *parent_dir = NULL, *prefix = NULL, *basename = NULL;
    bool is_special_dir = false;
    if (is_dir && (strcmp(clean_arg, "/") == 0 || strcmp(clean_arg, ".") == 0 || strcmp(clean_arg, "..") == 0)) {
      is_special_dir = true;
    } else {
      split_path(clean_arg, &parent_dir, &prefix, &basename);
      if (is_dir && (strcmp(basename, ".") == 0 || strcmp(basename, "..") == 0)) {
        is_special_dir = true;
      }
    }

    if (is_special_dir && !recursive) {
      fprintf(stderr, "Skipping directory: %s (cannot rename; use -r to recurse)\n", raw_arg);
      free(clean_arg);
      free(parent_dir);
      free(prefix);
      free(basename);
      continue;
    }

    if (!is_special_dir) {
      if (basename[0] == '.') {
        fprintf(stderr, "Warning: skipping hidden %s: %s\n", is_dir ? "directory" : "file", raw_arg);
        free(clean_arg);
        free(parent_dir);
        free(prefix);
        free(basename);
        continue;
      }
      if (!is_dir && strstr(basename, "Zone.Identifier") != NULL) {
        free(clean_arg);
        free(parent_dir);
        free(prefix);
        free(basename);
        continue;
      }
      if (is_dir && is_excluded_dir(basename)) {
        fprintf(stderr, "Warning: skipping excluded directory: %s\n", raw_arg);
        free(clean_arg);
        free(parent_dir);
        free(prefix);
        free(basename);
        continue;
      }
    }

    dev_t parent_dev = 0;
    ino_t parent_ino = 0;
    if (!is_special_dir) {
      struct stat parent_st;
      if (stat(parent_dir, &parent_st) != 0) {
        fprintf(stderr, "%s: %s: %s\n", prog_name, parent_dir, strerror(errno));
        free(clean_arg);
        free(parent_dir);
        free(prefix);
        free(basename);
        had_error = true;
        continue;
      }
      parent_dev = parent_st.st_dev;
      parent_ino = parent_st.st_ino;
    }

    // Deduplicate identical entries (e.g. "foo.txt" and "./foo.txt")
    bool duplicate = false;
    for (size_t j = 0; j < item_count; j++) {
      if (is_special_dir && items[j].is_special_dir) {
        if (items[j].dev == st.st_dev && items[j].ino == st.st_ino) {
          duplicate = true;
          break;
        }
      } else if (!is_special_dir && !items[j].is_special_dir) {
        if (items[j].parent_dev == parent_dev && items[j].parent_ino == parent_ino &&
            strcmp(items[j].basename, basename) == 0) {
          duplicate = true;
          break;
        }
      }
    }
    if (duplicate) {
      free(clean_arg);
      free(parent_dir);
      free(prefix);
      free(basename);
      continue;
    }

    char *real = realpath(clean_arg, NULL);
    if (!real) {
      fprintf(stderr, "%s: %s: %s\n", prog_name, raw_arg, strerror(errno));
      free(clean_arg);
      free(parent_dir);
      free(prefix);
      free(basename);
      had_error = true;
      continue;
    }

    if (item_count >= item_cap) {
      item_cap = item_cap ? item_cap * 2 : 32;
      ArgItem *tmp = realloc(items, item_cap * sizeof(ArgItem));
      if (!tmp) {
        fprintf(stderr, "Out of memory\n");
        exit(1);
      }
      items = tmp;
    }

    size_t idx = item_count++;
    items[idx] = (ArgItem){
        .path = clean_arg,
        .parent_dir = parent_dir,
        .prefix = prefix,
        .basename = basename,
        .sanitised = NULL,
        .real = real,
        .arg_index = idx,
        .dev = st.st_dev,
        .ino = st.st_ino,
        .parent_dev = parent_dev,
        .parent_ino = parent_ino,
        .is_dir = is_dir,
        .is_special_dir = is_special_dir,
    };
  }

  // With -r, an argument inside another directory argument (or a special dir
  // pointing at the same directory as a non-special dir arg) is already covered
  // by that directory's recursive scan; drop it to avoid duplicate commands.
  if (recursive) {
    for (size_t i = 0; i < item_count; i++) {
      for (size_t j = 0; j < item_count; j++) {
        if (j != i && items[j].is_dir &&
            (real_path_is_under(items[i].real, items[j].real) ||
             (items[i].is_special_dir && !items[j].is_special_dir && strcmp(items[i].real, items[j].real) == 0))) {
          items[i].dropped = true;
          break;
        }
      }
    }
    size_t kept = 0;
    for (size_t i = 0; i < item_count; i++) {
      if (items[i].dropped) {
        free(items[i].path);
        free(items[i].parent_dir);
        free(items[i].prefix);
        free(items[i].basename);
        free(items[i].real);
      } else {
        items[kept++] = items[i];
      }
    }
    item_count = kept;
  }

  // Phase 1: Recurse into any directory arguments first (depth-first, before renaming)
  if (recursive) {
    for (size_t i = 0; i < item_count; i++) {
      if (!items[i].is_dir)
        continue;
      char child_prefix[PATH_MAX];
      if (strcmp(items[i].path, ".") == 0) {
        child_prefix[0] = '\0';
      } else if (strcmp(items[i].path, "/") == 0) {
        snprintf(child_prefix, sizeof(child_prefix), "/");
      } else {
        snprintf(child_prefix, sizeof(child_prefix), "%s/", items[i].path);
      }
      scan_directory(items[i].path, true, child_prefix, &looked_at, &renamable, &dirs_renamable, NULL);
    }
  }

  // Phase 2: Compute sanitised names for all non-special arguments
  for (size_t i = 0; i < item_count; i++) {
    if (items[i].is_special_dir)
      continue;
    if (items[i].is_dir) {
      items[i].sanitised = !is_dvd_volume_dir(items[i].parent_dir, items[i].basename)
                               ? sanitise_dirname(items[i].basename)
                               : strdup(items[i].basename);
      dirs_looked_at++;
    } else {
      items[i].sanitised = sanitise(items[i].basename);
      looked_at++;
    }
  }

  if (item_count > 1)
    qsort(items, item_count, sizeof(ArgItem), compare_arg_items);

  // Phase 3: Emit mv commands with per-directory collision detection (files first, then dirs)
  DirClaimed *dir_claims = NULL;
  size_t dir_claim_count = 0;
  size_t dir_claim_cap = 0;

  for (int pass = 0; pass < 2; pass++) {
    bool want_dir = (pass == 1);
    for (size_t i = 0; i < item_count; i++) {
      if (items[i].is_special_dir || items[i].is_dir != want_dir)
        continue;
      if (strcmp(items[i].basename, items[i].sanitised) == 0)
        continue;

      DirClaimed *dc = get_or_init_dir_claimed(prog_name, &dir_claims, &dir_claim_count, &dir_claim_cap, &items[i],
                                               items, item_count);
      if (dc->unreadable) {
        had_error = true;
        skipped_unreadable = true;
        continue;
      }
      char *target = resolve_collision(&dc->claimed, items[i].sanitised, !want_dir);
      nameset_add(&dc->claimed, target);

      if (strcmp(items[i].sanitised, target) != 0) {
        fprintf(stderr, "Warning: collision avoided: '%s' -> '%s' (instead of '%s')\n", items[i].basename, target,
                items[i].sanitised);
      }

      char old_prefixed[PATH_MAX], new_prefixed[PATH_MAX];
      snprintf(old_prefixed, sizeof(old_prefixed), "%s%s", items[i].prefix, items[i].basename);
      snprintf(new_prefixed, sizeof(new_prefixed), "%s%s", items[i].prefix, target);
      emit_mv(old_prefixed, new_prefixed, items[i].basename, target);

      if (want_dir)
        dirs_renamable++;
      else
        renamable++;
      free(target);
    }
  }

  int total_looked_at = looked_at + dirs_looked_at;
  if (total_looked_at && !renamable && !dirs_renamable && !skipped_unreadable) {
    if (looked_at == 1 && dirs_looked_at == 0) {
      fprintf(stderr, "The specified file seems to have a sensible name already\n");
    } else if (looked_at == 0 && dirs_looked_at == 1) {
      fprintf(stderr, "The specified directory seems to have a sensible name already\n");
    } else if (dirs_looked_at == 0) {
      fprintf(stderr, "All %d specified files seem to have sensible names already\n", looked_at);
    } else if (looked_at == 0) {
      fprintf(stderr, "All %d specified directories seem to have sensible names already\n", dirs_looked_at);
    } else {
      fprintf(stderr, "All %d specified entries seem to have sensible names already\n", total_looked_at);
    }
  }

  // Cleanup
  for (size_t i = 0; i < dir_claim_count; i++)
    nameset_free(&dir_claims[i].claimed);
  free(dir_claims);

  for (size_t i = 0; i < item_count; i++) {
    free(items[i].path);
    free(items[i].parent_dir);
    free(items[i].prefix);
    free(items[i].basename);
    free(items[i].sanitised);
    free(items[i].real);
  }
  free(items);

  return had_error ? 1 : 0;
}

/**
 * @brief Main function to find files and generate rename commands.
 */
int main(int argc, char *argv[]) {
  bool recursive = false;
  bool stats_mode = false;
  int arg_start = 1;

  while (arg_start < argc && argv[arg_start][0] == '-' && argv[arg_start][1] != '\0') {
    if (strcmp(argv[arg_start], "--") == 0) {
      arg_start++;
      break;
    } else if (strcmp(argv[arg_start], "-r") == 0) {
      recursive = true;
    } else if (strcmp(argv[arg_start], "-s") == 0 || strcmp(argv[arg_start], "--stats") == 0) {
      stats_mode = true;
    } else if (strcmp(argv[arg_start], "-h") == 0 || strcmp(argv[arg_start], "--help") == 0) {
      print_usage(stdout, argv[0]);
      return 0;
    } else {
      fprintf(stderr, "Unknown option: %s\n\n", argv[arg_start]);
      print_usage(stderr, argv[0]);
      return 2;
    }
    arg_start++;
  }

  int file_argc = argc - arg_start;
  char **file_argv = argv + arg_start;

  if (stats_mode) {
    if (recursive || file_argc > 0) {
      print_usage(stderr, argv[0]);
      return 2;
    }
    return run_stats();
  }

  if (file_argc > 0) {
    return process_args(argv[0], file_argc, file_argv, recursive);
  }

  int looked_at = 0;
  int renamable = 0;
  int dirs_renamable = 0;

  scan_directory(".", recursive, "", &looked_at, &renamable, &dirs_renamable, NULL);

  // If no regular files and no directory renames were printed
  if (!looked_at && !dirs_renamable) {
    fprintf(stderr, "There seem to be no regular files in the working directory%s\n",
            recursive ? "" : " (use -r to recurse into subdirectories)");
    return 0;
  }

  // If regular files but no candidates for renaming
  if (looked_at && !renamable && !dirs_renamable) {
    char *working_dir = getcwd(NULL, 0);
    fprintf(stderr, "All %d regular files %s%s seem to have sensible names already\n", looked_at,
            recursive ? "under " : "in ", working_dir);
    free(working_dir);
  }

  return 0;
}

#endif