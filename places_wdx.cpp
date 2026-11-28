// Content plugin (WDX) that exposes the metadata the packer plugin writes into
// every extracted .url file, so Total Commander can show and sort bookmarks by
// url, visit count, last visit and the date they were added.
//
// Nothing is read from the profile anymore: the packer plugin already put a
// [Places] section into the .url file, and Total Commander hands this plugin
// either the real file or a temporary copy it unpacked from the archive.

#include <windows.h>

#include <string>

#define WDX_EXPORT extern "C" __declspec(dllexport)

namespace {

enum {
  ft_nomorefields = 0,
  ft_numeric_32 = 1,
  ft_string = 8,
  ft_datetime = 10,
  ft_stringw = 11,
  ft_nosuchfield = -1,
  ft_fileerror = -2,
  ft_fieldempty = -3
};

struct FieldDef {
  const char* name;
  int type;
  const char* units;
};

// FieldIndex is the position in this table; Total Commander caches the columns
// by index, so new fields may only be appended.
const FieldDef kFields[] = {
    {"url", ft_string, ""},        {"title", ft_string, ""},
    {"folder", ft_string, ""},     {"host", ft_string, ""},
    {"visits", ft_numeric_32, ""}, {"lastvisit", ft_datetime, ""},
    {"added", ft_datetime, ""},
};
const int kFieldCount = (int)(sizeof(kFields) / sizeof(kFields[0]));

struct ContentDefaultParamStruct {
  int size;
  DWORD pluginInterfaceVersionLow;
  DWORD pluginInterfaceVersionHi;
  char defaultIniName[MAX_PATH];
};

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return std::wstring();
  int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  if (len <= 0) return std::wstring();
  std::wstring out((size_t)len, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], len);
  return out;
}

std::string WideToUtf8(const std::wstring& s) {
  if (s.empty()) return std::string();
  int len = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0,
                                nullptr, nullptr);
  if (len <= 0) return std::string();
  std::string out((size_t)len, '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], len, nullptr,
                      nullptr);
  return out;
}

std::string WideToAnsi(const std::wstring& s) {
  if (s.empty()) return std::string();
  int len = WideCharToMultiByte(CP_ACP, 0, s.c_str(), (int)s.size(), nullptr, 0,
                                nullptr, nullptr);
  if (len <= 0) return std::string();
  std::string out((size_t)len, '\0');
  WideCharToMultiByte(CP_ACP, 0, s.c_str(), (int)s.size(), &out[0], len, nullptr,
                      nullptr);
  return out;
}

std::wstring AnsiToWide(const char* s) {
  if (!s || !*s) return std::wstring();
  const int len = (int)strlen(s);
  int wlen = MultiByteToWideChar(CP_ACP, 0, s, len, nullptr, 0);
  if (wlen <= 0) return std::wstring();
  std::wstring out((size_t)wlen, L'\0');
  MultiByteToWideChar(CP_ACP, 0, s, len, &out[0], wlen);
  return out;
}

// Total Commander asks for one field at a time, so a small trace of the calls
// is the only way to see whether it reaches the plugin inside an archive.
void AppendLog(const std::wstring& line) {
  static LONG calls = 0;
  if (InterlockedIncrement(&calls) > 200) return;
  wchar_t temp[MAX_PATH];
  DWORD len = GetTempPathW(MAX_PATH, temp);
  if (len == 0 || len + 20 >= MAX_PATH) return;
  lstrcatW(temp, L"places_wdx.log");
  HANDLE f = CreateFileW(temp, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  SYSTEMTIME st;
  GetLocalTime(&st);
  wchar_t stamp[32];
  swprintf(stamp, 32, L"%04u-%02u-%02u %02u:%02u:%02u ", (unsigned)st.wYear,
           (unsigned)st.wMonth, (unsigned)st.wDay, (unsigned)st.wHour,
           (unsigned)st.wMinute, (unsigned)st.wSecond);
  const std::string text = WideToUtf8(std::wstring(stamp) + line + L"\r\n");
  DWORD written = 0;
  WriteFile(f, text.data(), (DWORD)text.size(), &written, nullptr);
  CloseHandle(f);
}

bool ReadWholeFile(const std::wstring& path, std::string& out) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  char buf[4096];
  DWORD got = 0;
  while (out.size() < 256 * 1024 &&
         ReadFile(f, buf, (DWORD)sizeof(buf), &got, nullptr) && got > 0) {
    out.append(buf, got);
  }
  CloseHandle(f);
  return true;
}

std::string Trim(const std::string& s) {
  size_t start = 0;
  size_t end = s.size();
  while (start < end && (s[start] == ' ' || s[start] == '\t')) ++start;
  while (end > start &&
         (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r')) {
    --end;
  }
  return s.substr(start, end - start);
}

// Minimal INI reader: the .url files hold one [InternetShortcut] and one
// [Places] section, so a full parser would be overkill.
std::string IniLookup(const std::string& text, const char* section,
                      const char* key) {
  const std::string header = std::string("[") + section + "]";
  bool inSection = false;
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    std::string line = Trim(text.substr(pos, end - pos));
    pos = end + 1;
    if (line.empty() || line[0] == ';') continue;
    if (line[0] == '[') {
      inSection = _stricmp(line.c_str(), header.c_str()) == 0;
      continue;
    }
    if (!inSection) continue;
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    if (_stricmp(Trim(line.substr(0, eq)).c_str(), key) != 0) continue;
    return Trim(line.substr(eq + 1));
  }
  return std::string();
}

std::wstring HostFromUrl(const std::wstring& url) {
  size_t start = url.find(L"://");
  start = (start == std::wstring::npos) ? 0 : start + 3;
  size_t end = url.find_first_of(L"/?#", start);
  if (end == std::wstring::npos) end = url.size();
  return url.substr(start, end - start);
}

// "YYYY-MM-DD hh:mm" as written by the packer plugin, interpreted in local time.
bool ParseLocalDateTime(const std::wstring& text, FILETIME& out) {
  unsigned year = 0, month = 0, day = 0, hour = 0, minute = 0;
  if (swscanf(text.c_str(), L"%u-%u-%u %u:%u", &year, &month, &day, &hour,
              &minute) < 5) {
    return false;
  }
  if (year < 1601 || month < 1 || month > 12 || day < 1 || day > 31) return false;
  SYSTEMTIME st;
  ZeroMemory(&st, sizeof(st));
  st.wYear = (WORD)year;
  st.wMonth = (WORD)month;
  st.wDay = (WORD)day;
  st.wHour = (WORD)hour;
  st.wMinute = (WORD)minute;
  FILETIME local;
  if (!SystemTimeToFileTime(&st, &local)) return false;
  return LocalFileTimeToFileTime(&local, &out) != 0;  // TC wants UTC
}

int WriteString(const std::wstring& value, void* fieldValue, int maxlen,
                bool wide) {
  if (value.empty()) return ft_fieldempty;
  if (wide) {
    const int chars = maxlen / 2;
    if (chars <= 0) return ft_fieldempty;
    lstrcpynW(reinterpret_cast<WCHAR*>(fieldValue), value.c_str(), chars);
    return ft_stringw;
  }
  const std::string ansi = WideToAnsi(value);
  if (ansi.empty()) return ft_fieldempty;
  lstrcpynA(reinterpret_cast<char*>(fieldValue), ansi.c_str(), maxlen);
  return ft_string;
}

int GetFieldValue(const std::wstring& path, int fieldIndex, void* fieldValue,
                  int maxlen, bool wide) {
  if (fieldIndex < 0 || fieldIndex >= kFieldCount) return ft_nosuchfield;
  std::string text;
  if (!ReadWholeFile(path, text)) {
    AppendLog(L"ContentGetValue file error: " + path);
    return ft_fileerror;
  }
  AppendLog(L"ContentGetValue field=" + std::to_wstring(fieldIndex) + L" " + path);

  if (kFields[fieldIndex].type == ft_datetime) {
    const char* key = (fieldIndex == 5) ? "LastVisit" : "Added";
    FILETIME ft;
    if (!ParseLocalDateTime(Utf8ToWide(IniLookup(text, "Places", key)), ft)) {
      return ft_fieldempty;
    }
    *reinterpret_cast<FILETIME*>(fieldValue) = ft;
    return ft_datetime;
  }

  if (kFields[fieldIndex].type == ft_numeric_32) {
    const std::string raw = IniLookup(text, "Places", "Visits");
    if (raw.empty()) return ft_fieldempty;
    *reinterpret_cast<int*>(fieldValue) = atoi(raw.c_str());
    return ft_numeric_32;
  }

  switch (fieldIndex) {
    case 0:  // url, present in every .url file even without our metadata
      return WriteString(Utf8ToWide(IniLookup(text, "InternetShortcut", "URL")),
                         fieldValue, maxlen, wide);
    case 1:
      return WriteString(Utf8ToWide(IniLookup(text, "Places", "Title")),
                         fieldValue, maxlen, wide);
    case 2:
      return WriteString(Utf8ToWide(IniLookup(text, "Places", "Folder")),
                         fieldValue, maxlen, wide);
    case 3:
      return WriteString(
          HostFromUrl(Utf8ToWide(IniLookup(text, "InternetShortcut", "URL"))),
          fieldValue, maxlen, wide);
    default:
      break;
  }
  return ft_nosuchfield;
}

}  // namespace

WDX_EXPORT void __stdcall ContentSetDefaultParams(ContentDefaultParamStruct* dps) {
  (void)dps;
  AppendLog(L"ContentSetDefaultParams");
}

WDX_EXPORT int __stdcall ContentGetDetectString(char* DetectString, int maxlen) {
  lstrcpynA(DetectString, "EXT=\"URL\"", maxlen);
  return 0;
}

WDX_EXPORT int __stdcall ContentGetSupportedField(int FieldIndex,
                                                  char* FieldName, char* Units,
                                                  int maxlen) {
  if (FieldIndex < 0 || FieldIndex >= kFieldCount) return ft_nomorefields;
  lstrcpynA(FieldName, kFields[FieldIndex].name, maxlen);
  if (Units) lstrcpynA(Units, kFields[FieldIndex].units, maxlen);
  return kFields[FieldIndex].type;
}

WDX_EXPORT int __stdcall ContentGetValue(char* FileName, int FieldIndex,
                                         int UnitIndex, void* FieldValue,
                                         int maxlen, int flags) {
  (void)UnitIndex;
  (void)flags;
  return GetFieldValue(AnsiToWide(FileName), FieldIndex, FieldValue, maxlen,
                       false);
}

WDX_EXPORT int __stdcall ContentGetValueW(WCHAR* FileName, int FieldIndex,
                                          int UnitIndex, void* FieldValue,
                                          int maxlen, int flags) {
  (void)UnitIndex;
  (void)flags;
  return GetFieldValue(FileName ? std::wstring(FileName) : std::wstring(),
                       FieldIndex, FieldValue, maxlen, true);
}
