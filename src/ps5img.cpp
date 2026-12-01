// ps5img: command-line tool for PS5 packages and images (.pkg, .ffpfsc, .ffpfs, .ffpkg, .exfat).
// It drives far-ps5pkg's format handlers through the same 7-Zip COM interfaces Far's ArcLite uses.
// The commands are described in docs/MANUAL.md.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "handler.h"
#include "fs.h"
#include "pkgmake.h"

#define PS5IMG_VERSION "1.1.0"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace ps5;

static const wchar_t* kFmtNames[kFmtCount] = {L"ffpkg", L"exfat", L"ffpfsc", L"ffpfs", L"pkg"};
static const unsigned kOpenOrder[] = {kFmtPkg, kFmtFfpfsc, kFmtPfs, kFmtExfat, kFmtUfs2};

// ---- file streams ----
class FileStream : public IInStream, public IOutStream, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_2(IInStream, IOutStream)
 public:
  HANDLE h = INVALID_HANDLE_VALUE;
  ~FileStream() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
  bool open_read(const std::wstring& p) {
    h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    return h != INVALID_HANDLE_VALUE;
  }
  bool create(const std::wstring& p) {
    h = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    return h != INVALID_HANDLE_VALUE;
  }
  Z7_COM7F_IMF(Read(void* d, UInt32 n, UInt32* got)) override {
    DWORD r = 0;
    BOOL ok = ReadFile(h, d, n, &r, nullptr);
    if (got) *got = r;
    return ok ? S_OK : HRESULT_FROM_WIN32(GetLastError());
  }
  Z7_COM7F_IMF(Write(const void* d, UInt32 n, UInt32* got)) override {
    DWORD r = 0;
    BOOL ok = WriteFile(h, d, n, &r, nullptr);
    if (got) *got = r;
    return ok ? S_OK : HRESULT_FROM_WIN32(GetLastError());
  }
  Z7_COM7F_IMF(Seek(Int64 off, UInt32 origin, UInt64* np)) override {
    LARGE_INTEGER li, out;
    li.QuadPart = off;
    if (!SetFilePointerEx(h, li, &out, origin)) return HRESULT_FROM_WIN32(GetLastError());
    if (np) *np = (UInt64)out.QuadPart;
    return S_OK;
  }
  Z7_COM7F_IMF(SetSize(UInt64 n)) override {
    LARGE_INTEGER li;
    li.QuadPart = (LONGLONG)n;
    return SetFilePointerEx(h, li, nullptr, FILE_BEGIN) && SetEndOfFile(h) ? S_OK : E_FAIL;
  }
};

static std::wstring wstr(const char* s) { return utf8_to_wide(s); }

// One progress line on the console (stderr): percentage, bytes done of total, speed and time left,
// redrawn at most 4 times a second. Nothing is drawn when stderr is redirected to a file or a pipe.
class ProgressLine {
 public:
  void start(u64 total) {
    total_ = total;
    t0_ = GetTickCount64();
    last_ = 0;
    DWORD mode;
    tty_ = GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &mode) != 0;
    wchar_t force[8];
    if (GetEnvironmentVariableW(L"PS5IMG_PROGRESS", force, 8)) tty_ = force[0] != L'0';
  }
  void update(u64 done) {
    done_ = done;
    if (!tty_ || !total_) return;
    ULONGLONG now = GetTickCount64();
    if (now - last_ < 250 && done < total_) return;
    last_ = now;
    double secs = (now - t0_) / 1000.0;
    double rate = secs > 0.5 ? done / secs : 0;
    char eta[32] = "";
    if (rate > 0 && done < total_) clock_str(eta, sizeof eta, (total_ - done) / rate);
    char line[160];
    snprintf(line, sizeof line, "%5.1f%%  %s / %s  %s/s  %s%s", total_ ? 100.0 * done / total_ : 0.0,
             size_str(done).c_str(), size_str(total_).c_str(), rate > 0 ? size_str((u64)rate).c_str() : "-",
             eta[0] ? "ETA " : "", eta);
    fprintf(stderr, "\r%-78s", line);
    drawn_ = true;
  }
  // Clears the line; with summary, prints how long it took and the average speed.
  void finish(bool summary) {
    if (!tty_) return;
    if (drawn_) fprintf(stderr, "\r%-78s\r", "");
    drawn_ = false;
    if (summary && total_) {
      double secs = (GetTickCount64() - t0_) / 1000.0;
      char took[32];
      clock_str(took, sizeof took, secs);
      if (secs >= 1) fprintf(stderr, "%s in %s (%s/s)\n", size_str(done_).c_str(), took, size_str((u64)(done_ / secs)).c_str());
      else fprintf(stderr, "%s in under a second\n", size_str(done_).c_str());
    }
  }

 private:
  static std::string size_str(u64 n) {
    char b[32];
    if (n >= (1ull << 30)) snprintf(b, sizeof b, "%.2f GB", n / 1073741824.0);
    else if (n >= (1ull << 20)) snprintf(b, sizeof b, "%.1f MB", n / 1048576.0);
    else snprintf(b, sizeof b, "%.0f KB", n / 1024.0);
    return b;
  }
  static void clock_str(char* b, size_t n, double secs) {
    u64 s = (u64)(secs + 0.5);
    if (s >= 3600) snprintf(b, n, "%llu:%02llu:%02llu", s / 3600, s / 60 % 60, s % 60);
    else snprintf(b, n, "%llu:%02llu", s / 60, s % 60);
  }
  u64 total_ = 0, done_ = 0;
  ULONGLONG t0_ = 0, last_ = 0;
  bool tty_ = false, drawn_ = false;
};
static ProgressLine g_progress;

static void die(const char* fmt, ...) {
  g_progress.finish(false);
  fflush(stdout);
  va_list a;
  va_start(a, fmt);
  vfprintf(stderr, fmt, a);
  va_end(a);
  fputc('\n', stderr);
  exit(1);
}

// With PS5IMG_DLL=<path to ps5pkg.format> the handlers come from the DLL's exports
// (CreateObject / GetHandlerProperty2), exactly as ArcLite and 7-Zip load them.
static IInArchive* make_handler(unsigned fmt) {
  static HMODULE dll = [] {
    wchar_t p[MAX_PATH];
    return GetEnvironmentVariableW(L"PS5IMG_DLL", p, MAX_PATH) ? LoadLibraryW(p) : (HMODULE) nullptr;
  }();
  if (!dll) return create_handler(fmt);
  using GetProp2 = HRESULT(WINAPI*)(UInt32, PROPID, PROPVARIANT*);
  using Create = HRESULT(WINAPI*)(const GUID*, const GUID*, void**);
  auto gp = (GetProp2)GetProcAddress(dll, "GetHandlerProperty2");
  auto co = (Create)GetProcAddress(dll, "CreateObject");
  if (!gp || !co) die("DLL lacks exports");
  PROPVARIANT v;
  PropVariantInit(&v);
  if (gp(fmt, NArchive::NHandlerPropID::kClassID, &v) != S_OK || v.vt != VT_BSTR) die("no class id");
  GUID clsid;
  memcpy(&clsid, v.bstrVal, sizeof clsid);
  PropVariantClear(&v);
  void* obj = nullptr;
  if (co(&clsid, &IID_IInArchive, &obj) != S_OK) die("CreateObject failed");
  return (IInArchive*)obj;
}

struct Opened {
  CMyComPtr<IInArchive> arc;
  unsigned fmt = 0;
};

static bool open_image(const std::wstring& path, Opened& o, int force_fmt = -1) {
  for (unsigned f : kOpenOrder) {
    if (force_fmt >= 0 && (unsigned)force_fmt != f) continue;
    CMyComPtr<IInStream> s;
    auto* fs = new FileStream;
    s = fs;
    if (!fs->open_read(path)) die("cannot open %ls", path.c_str());
    CMyComPtr<IInArchive> a;
    a.Attach(make_handler(f));
    if (a->Open(s, nullptr, nullptr) == S_OK) {
      o.arc = a;
      o.fmt = f;
      return true;
    }
  }
  return false;
}

static std::wstring prop_string(IInArchive* a, UInt32 i, PROPID id) {
  PROPVARIANT v;
  PropVariantInit(&v);
  a->GetProperty(i, id, &v);
  std::wstring s = v.vt == VT_BSTR ? v.bstrVal : L"";
  PropVariantClear(&v);
  return s;
}
static u64 prop_num(IInArchive* a, UInt32 i, PROPID id) {
  PROPVARIANT v;
  PropVariantInit(&v);
  a->GetProperty(i, id, &v);
  u64 r = v.vt == VT_UI8 ? v.uhVal.QuadPart : v.vt == VT_UI4 ? v.ulVal : 0;
  return r;
}
static bool prop_flag(IInArchive* a, UInt32 i, PROPID id) {
  PROPVARIANT v;
  PropVariantInit(&v);
  a->GetProperty(i, id, &v);
  return v.vt == VT_BOOL && v.boolVal != VARIANT_FALSE;
}
static u64 prop_ft(IInArchive* a, UInt32 i, PROPID id) {
  PROPVARIANT v;
  PropVariantInit(&v);
  a->GetProperty(i, id, &v);
  return v.vt == VT_FILETIME ? (((u64)v.filetime.dwHighDateTime << 32) | v.filetime.dwLowDateTime) : 0;
}

// ---- extract ----
class ExtractCb : public IArchiveExtractCallback, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_1(IArchiveExtractCallback)
 public:
  IInArchive* arc = nullptr;
  std::wstring outdir;  // empty = test
  int errors = 0;
  u64 total = 0;
  std::wstring cur;
  Z7_COM7F_IMF(SetTotal(UInt64 t)) override {
    total = t;
    g_progress.start(t);
    return S_OK;
  }
  Z7_COM7F_IMF(SetCompleted(const UInt64* c)) override {
    if (c) g_progress.update(*c);
    return S_OK;
  }
  Z7_COM7F_IMF(GetStream(UInt32 i, ISequentialOutStream** out, Int32 mode)) override {
    *out = nullptr;
    cur = prop_string(arc, i, kpidPath);
    if (outdir.empty() || mode != NArchive::NExtract::NAskMode::kExtract) return S_OK;
    std::wstring full = outdir + L"\\" + cur;
    if (prop_flag(arc, i, kpidIsDir)) {
      SHCreateDirectory(full);
      return S_OK;
    }
    SHCreateDirectory(full.substr(0, full.find_last_of(L'\\')));
    auto* fs = new FileStream;
    CMyComPtr<IOutStream> s = fs;
    if (!fs->create(full)) {
      g_progress.finish(false);
      fprintf(stderr, "cannot create %ls\n", full.c_str());
      errors++;
      return S_OK;
    }
    u64 mt = prop_ft(arc, i, kpidMTime);
    if (mt) {
      FILETIME ft{(DWORD)mt, (DWORD)(mt >> 32)};
      SetFileTime(fs->h, nullptr, nullptr, &ft);
    }
    *out = s.Detach();
    return S_OK;
  }
  Z7_COM7F_IMF(PrepareOperation(Int32)) override { return S_OK; }
  Z7_COM7F_IMF(SetOperationResult(Int32 r)) override {
    if (r != NArchive::NExtract::NOperationResult::kOK) {
      g_progress.finish(false);
      fprintf(stderr, "ERROR %d: %ls\n", (int)r, cur.c_str());
      errors++;
    }
    return S_OK;
  }
  static void SHCreateDirectory(const std::wstring& p) {
    if (p.empty() || CreateDirectoryW(p.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS) return;
    auto k = p.find_last_of(L'\\');
    if (k != std::wstring::npos) SHCreateDirectory(p.substr(0, k));
    CreateDirectoryW(p.c_str(), nullptr);
  }
};

// ---- update ----
struct UpItem {
  bool from_old = false;
  UInt32 old_index = 0;
  bool new_props = true;
  std::wstring path;  // archive path
  std::wstring src;   // disk file for new data
  IInArchiveGetStream* from_arc = nullptr;  // or this item of another open image (conv)
  UInt32 from_index = 0;
  bool dir = false;
  u64 size = 0, mtime = 0;
};

class UpdateCb : public IArchiveUpdateCallback, public CMyUnknownImp {
  Z7_COM_UNKNOWN_IMP_1(IArchiveUpdateCallback)
 public:
  std::vector<UpItem> items;
  u64 total = 0, last = 0;
  Z7_COM7F_IMF(SetTotal(UInt64 t)) override {
    total = t;
    g_progress.start(t);
    return S_OK;
  }
  Z7_COM7F_IMF(SetCompleted(const UInt64* c)) override {
    if (c) g_progress.update(*c);
    return S_OK;
  }
  Z7_COM7F_IMF(GetUpdateItemInfo(UInt32 i, Int32* nd, Int32* np, UInt32* old)) override {
    const auto& it = items[i];
    if (nd) *nd = it.from_old ? 0 : 1;
    if (np) *np = it.new_props ? 1 : 0;
    if (old) *old = it.from_old ? it.old_index : (UInt32)(Int32)-1;
    return S_OK;
  }
  Z7_COM7F_IMF(GetProperty(UInt32 i, PROPID id, PROPVARIANT* v)) override {
    const auto& it = items[i];
    v->vt = VT_EMPTY;
    switch (id) {
      case kpidPath: prop_str(v, it.path); break;
      case kpidIsDir: prop_bool(v, it.dir); break;
      case kpidSize: prop_u64(v, it.size); break;
      case kpidMTime: if (it.mtime) prop_time(v, it.mtime); break;
      case kpidIsAnti: prop_bool(v, false); break;
    }
    return S_OK;
  }
  Z7_COM7F_IMF(GetStream(UInt32 i, ISequentialInStream** s)) override {
    *s = nullptr;
    const auto& it = items[i];
    if (it.dir || it.from_old) return S_OK;
    if (it.from_arc) {
      HRESULT hr = it.from_arc->GetStream(it.from_index, s);
      if (hr != S_OK || !*s) {
        g_progress.finish(false);
        fprintf(stderr, "\ncannot read %ls from the source image\n", it.path.c_str());
        return E_FAIL;
      }
      return S_OK;
    }
    auto* fs = new FileStream;
    CMyComPtr<IInStream> st = fs;
    if (!fs->open_read(it.src)) return HRESULT_FROM_WIN32(GetLastError());
    *s = st.Detach();
    return S_OK;
  }
  Z7_COM7F_IMF(SetOperationResult(Int32)) override { return S_OK; }
};

static void scan_dir(const std::wstring& disk, const std::wstring& arcpath, std::vector<UpItem>& out) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((disk + L"\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    std::wstring n = fd.cFileName;
    if (n == L"." || n == L"..") continue;
    UpItem it;
    it.path = arcpath.empty() ? n : arcpath + L"/" + n;
    it.src = disk + L"\\" + n;
    it.dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    it.size = ((u64)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    it.mtime = ((u64)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
    out.push_back(it);
    if (it.dir) scan_dir(it.src, it.path, out);
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

static int run_update(const std::wstring& target, unsigned fmt, IInArchive* old_arc, UpdateCb* cb,
                      const std::vector<std::pair<std::wstring, std::wstring>>& opts) {
  CMyComPtr<IOutArchive> out;
  CMyComPtr<IInArchive> fresh;
  if (old_arc) {
    if (old_arc->QueryInterface(IID_IOutArchive, (void**)&out) != S_OK) die("format is read-only");
  } else {
    fresh.Attach(make_handler(fmt));
    if (fresh->QueryInterface(IID_IOutArchive, (void**)&out) != S_OK) die("format is read-only");
  }
  if (!opts.empty()) {
    CMyComPtr<ISetProperties> sp;
    out->QueryInterface(IID_ISetProperties, (void**)&sp);
    std::vector<const wchar_t*> names;
    std::vector<PROPVARIANT> vals(opts.size());
    for (size_t i = 0; i < opts.size(); i++) {
      names.push_back(opts[i].first.c_str());
      PropVariantInit(&vals[i]);
      if (!opts[i].second.empty()) prop_str(&vals[i], opts[i].second);
      else prop_bool(&vals[i], true);
    }
    if (sp) sp->SetProperties(names.data(), vals.data(), (UInt32)opts.size());
  }
  std::wstring tmp = target + L".tmp";
  HRESULT hr;
  {
    auto* fs = new FileStream;
    CMyComPtr<IOutStream> os = fs;
    if (!fs->create(tmp)) die("cannot create %ls", tmp.c_str());
    hr = out->UpdateItems(os, (UInt32)cb->items.size(), cb);
  }
  g_progress.finish(hr == S_OK);
  if (hr != S_OK) {
    DeleteFileW(tmp.c_str());
    die("update failed: hr=0x%08lX", (unsigned long)hr);
  }
  out.Release();
  if (old_arc) old_arc->Close();
  if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) die("cannot replace %ls", target.c_str());
  return 0;
}

static std::vector<std::pair<std::wstring, std::wstring>> parse_opts(int argc, wchar_t** argv, int from) {
  std::vector<std::pair<std::wstring, std::wstring>> r;
  for (int i = from; i < argc; i++) {
    std::wstring a = argv[i];
    if (a.size() < 2 || a[0] != L'-') continue;
    auto eq = a.find(L'=');
    r.push_back({a.substr(1, eq == std::wstring::npos ? std::wstring::npos : eq - 1),
                 eq == std::wstring::npos ? L"" : a.substr(eq + 1)});
  }
  return r;
}

// conv to .pkg: Publishing Tools reads files from disk, so the items are unpacked into
// <out.pkg>.unpacked, built there with pkg_make (c pkg) and the folder deleted unless -keep is given.
static int conv_to_pkg(const std::wstring& target, const std::vector<UpItem>& items,
                       const std::vector<std::pair<std::wstring, std::wstring>>& opts, bool dry) {
  wchar_t full[MAX_PATH * 4];
  GetFullPathNameW(target.c_str(), MAX_PATH * 4, full, nullptr);
  const std::wstring out = full, unpack = out + L".unpacked";
  bool keep = false;
  for (auto& o : opts) keep = keep || o.first == L"keep";
  std::vector<std::wstring> bad, longp;
  u64 total = 0;
  size_t files = 0;
  for (auto& it : items) {
    std::wstring p = it.path;
    for (size_t a = 0, b; a <= p.size(); a = b + 1) {
      b = p.find(L'/', a);
      if (b == std::wstring::npos) b = p.size();
      if (!pkg_name_ok(p.substr(a, b - a))) {
        bad.push_back(p);
        break;
      }
    }
    if (unpack.size() + 1 + p.size() >= MAX_PATH) longp.push_back(p);
    if (!it.dir) {
      total += it.size;
      files++;
    }
  }
  auto refuse = [](const std::vector<std::wstring>& v, const char* why) {
    for (size_t i = 0; i < v.size() && i < 20; i++) fprintf(stderr, "  %ls\n", v[i].c_str());
    if (v.size() > 20) fprintf(stderr, "  ... and %zu more\n", v.size() - 20);
    die("%zu path(s) above %s", v.size(), why);
  };
  if (!bad.empty()) refuse(bad, "cannot go into a package: Publishing Tools accepts only ASCII names without < > ; % or \"..\"");
  if (!longp.empty())
    refuse(longp, "would be 260 characters or longer once unpacked beside the package, which Publishing Tools cannot read; write the package to a shorter path");
  if (dry) {
    for (auto& it : items)
      if (!it.dir) printf("%14llu  %ls\n", (unsigned long long)it.size, it.path.c_str());
    printf("would unpack %zu files (%llu bytes) to %ls and build %ls with Publishing Tools\n", files,
           (unsigned long long)total, unpack.c_str(), out.c_str());
    return 0;
  }
  if (GetFileAttributesW(unpack.c_str()) != INVALID_FILE_ATTRIBUTES) die("%ls already exists; remove it first", unpack.c_str());
  printf("unpacking %zu files (%llu bytes) to %ls\n", files, (unsigned long long)total, unpack.c_str());
  ExtractCb::SHCreateDirectory(unpack);
  g_progress.start(total);
  u64 done = 0;
  std::vector<char> buf(1 << 20);
  for (auto& it : items) {
    std::wstring path = it.path;
    std::replace(path.begin(), path.end(), L'/', L'\\');
    std::wstring dst = unpack + L"\\" + path;
    if (it.dir) {
      ExtractCb::SHCreateDirectory(dst);
      continue;
    }
    ExtractCb::SHCreateDirectory(dst.substr(0, dst.find_last_of(L'\\')));
    CMyComPtr<ISequentialInStream> s;
    if (it.from_arc->GetStream(it.from_index, &s) != S_OK || !s) die("cannot read %ls from the source", it.path.c_str());
    HANDLE h = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) die("cannot create %ls", dst.c_str());
    for (;;) {
      UInt32 got = 0;
      if (s->Read(buf.data(), (UInt32)buf.size(), &got) != S_OK) {
        CloseHandle(h);
        die("cannot read %ls from the source", it.path.c_str());
      }
      if (!got) break;
      DWORD w = 0;
      if (!WriteFile(h, buf.data(), got, &w, nullptr) || w != got) {
        CloseHandle(h);
        die("cannot write %ls (disk full?)", dst.c_str());
      }
      done += got;
      g_progress.update(done);
    }
    CloseHandle(h);
  }
  g_progress.finish(true);
  int rc = pkg_make(out, unpack, opts);
  if (keep) {
    printf("unpacked folder kept: %ls\n", unpack.c_str());
  } else {
    std::error_code ec;
    std::filesystem::remove_all(unpack, ec);
    if (ec) fprintf(stderr, "could not delete %ls: %s\n", unpack.c_str(), ec.message().c_str());
  }
  return rc;
}

int wmain(int argc, wchar_t** argv) {
  if (argc == 2 && (_wcsicmp(argv[1], L"--version") == 0 || _wcsicmp(argv[1], L"-v") == 0)) {
    printf("ps5img %s\n", PS5IMG_VERSION);
    return 0;
  }
  if (argc < 3) {
    fprintf(stderr,
            "ps5img %s - PS5 package and image tool (.pkg .ffpfsc .ffpfs .ffpkg .exfat)\n\n"
            "  ps5img l <image>                       list files\n"
            "  ps5img t <image>                       test: read every file\n"
            "  ps5img x <image> <outdir> [path...]    extract all, or only these files/folders\n"
            "  ps5img c [ffpfsc|ffpfs|ffpkg|exfat|pkg] <image> <srcdir> [options]\n"
            "                                         create an image or package from a folder\n"
            "                                         (format from the extension when not given)\n"
            "    image options:   -inner=exfat|ufs2|pfs  -x=0-9  -store  -mt=N  -label=X  -free=MiB  -bs=N\n"
            "    package options: -pubcmd=<prospero-pub-cmd.exe>  -passcode=X  -level=0-9  -chunks=N\n"
            "                     -keystone=keep|new  -verify  -keep  -force\n"
            "                     (a package is built by Sony's Publishing Tools, which you supply)\n"
            "  ps5img conv <image or .pkg> <new .ffpfsc|.ffpfs|.ffpkg|.exfat|.pkg> [-dry] [options of c]\n"
            "                                         convert; images are streamed, a .pkg is built from\n"
            "                                         a temporary <out.pkg>.unpacked folder\n"
            "  ps5img a <image> <srcdir> [destdir]    add or replace files\n"
            "  ps5img d <image> <path>...             delete files or folders\n"
            "  ps5img --version\n\n"
            "Manual: https://github.com/danzig666/ps5img/blob/main/docs/MANUAL.md\n",
            PS5IMG_VERSION);
    return 2;
  }
  std::wstring cmd = argv[1];
  if (cmd == L"l" || cmd == L"t" || cmd == L"x") {
    Opened o;
    if (!open_image(argv[2], o)) die("not a supported image: %ls", argv[2]);
    UInt32 n = 0;
    o.arc->GetNumberOfItems(&n);
    PROPVARIANT v;
    PropVariantInit(&v);
    o.arc->GetArchiveProperty(kpidComment, &v);
    printf("format: %ls\n", format_info(o.fmt).name);
    if (v.vt == VT_BSTR) printf("%ls\n", v.bstrVal);
    PropVariantClear(&v);
    if (cmd == L"l") {
      u64 files = 0, bytes = 0;
      for (UInt32 i = 0; i < n; i++) {
        bool d = prop_flag(o.arc, i, kpidIsDir);
        u64 sz = prop_num(o.arc, i, kpidSize), pk = prop_num(o.arc, i, kpidPackSize);
        printf("%s %14llu %14llu  %ls\n", d ? "D" : "-", sz, pk, prop_string(o.arc, i, kpidPath).c_str());
        if (!d) { files++; bytes += sz; }
      }
      printf("%llu files, %llu bytes\n", files, bytes);
      return 0;
    }
    auto* cb = new ExtractCb;
    CMyComPtr<IArchiveExtractCallback> c = cb;
    cb->arc = o.arc;
    if (cmd == L"x") {
      if (argc < 4) die("missing output dir");
      wchar_t full[MAX_PATH * 4];
      GetFullPathNameW(argv[3], MAX_PATH * 4, full, nullptr);
      cb->outdir = std::wstring(L"\\\\?\\") + full;  // long-path prefix
      ExtractCb::SHCreateDirectory(cb->outdir);
    }
    // optional path filters (prefix match, case-insensitive)
    std::vector<UInt32> sel;
    bool filtered = argc > 4 && cmd == L"x";
    if (filtered) {
      for (UInt32 i = 0; i < n; i++) {
        std::wstring p = prop_string(o.arc, i, kpidPath);
        for (int a = 4; a < argc; a++) {
          std::wstring f = argv[a];
          std::replace(f.begin(), f.end(), L'/', L'\\');
          if (_wcsnicmp(p.c_str(), f.c_str(), f.size()) == 0 && (p.size() == f.size() || p[f.size()] == L'\\')) {
            sel.push_back(i);
            break;
          }
        }
      }
    }
    HRESULT hr = filtered ? o.arc->Extract(sel.data(), (UInt32)sel.size(), 0, c)
                          : o.arc->Extract(nullptr, (UInt32)(Int32)-1, cmd == L"t" ? 1 : 0, c);
    if (hr != S_OK) die("extract failed: hr=0x%08lX", (unsigned long)hr);
    g_progress.finish(true);
    printf("%s: %d errors\n", cmd == L"t" ? "test" : "extract", cb->errors);
    return cb->errors ? 1 : 0;
  }
  if (cmd == L"c") {
    // ps5img c [fmt] <image> <srcdir>: without fmt the image's extension decides
    int fmt = -1, a = 2;
    if (argc > 2)
      for (unsigned i = 0; i < kFmtCount; i++)
        if (_wcsicmp(argv[2], kFmtNames[i]) == 0) fmt = (int)i;
    if (fmt >= 0) {
      a = 3;
    } else if (argc > 2) {
      std::wstring img = argv[2];
      auto dot = img.find_last_of(L'.');
      std::wstring ext = dot == std::wstring::npos ? L"" : img.substr(dot + 1);
      for (unsigned i = 0; i < kFmtCount; i++)
        if (_wcsicmp(ext.c_str(), kFmtNames[i]) == 0) fmt = (int)i;
      if (_wcsicmp(ext.c_str(), L"pfs") == 0) fmt = kFmtPfs;
      if (fmt < 0)
        die("cannot tell the format from '%ls'; use .ffpkg .exfat .ffpfsc .ffpfs, or give it: ps5img c <fmt> <image> <srcdir>",
            argv[2]);
    }
    if (argc < a + 2) die("usage: ps5img c [ffpkg|exfat|ffpfsc|ffpfs|pkg] <image> <srcdir>");
    if (fmt == kFmtPkg) return pkg_make(argv[a], argv[a + 1], parse_opts(argc, argv, a + 2));
    auto* cb = new UpdateCb;
    CMyComPtr<IArchiveUpdateCallback> c = cb;
    scan_dir(argv[a + 1], L"", cb->items);
    return run_update(argv[a], (unsigned)fmt, nullptr, cb, parse_opts(argc, argv, a + 2));
  }
  if (cmd == L"conv") {
    // ps5img conv <source image> <new image> [opts]: copies every file into a new image of the format
    // the new image's extension names, straight from the source (no temporary folder). From a package,
    // the metadata entries a game dump keeps in sce_sys (param.json, icons, pic*, nptitle.dat, playgo-*,
    // trophy2/, uds/, licence files, ...) go back to sce_sys; package-only entries are left out.
    // A .pkg target is built by Publishing Tools, which reads files from disk: the source is unpacked
    // to <out.pkg>.unpacked first (same sce_sys mapping), then built like c pkg and the folder deleted.
    if (argc < 4) die("usage: ps5img conv <source image or .pkg> <new .ffpfsc|.ffpfs|.ffpkg|.exfat|.pkg> [options]");
    std::wstring target = argv[3];
    auto dot = target.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? L"" : target.substr(dot + 1);
    int fmt = -1;
    for (unsigned i = 0; i < kFmtCount; i++)
      if (_wcsicmp(ext.c_str(), kFmtNames[i]) == 0) fmt = (int)i;
    if (_wcsicmp(ext.c_str(), L"pfs") == 0) fmt = kFmtPfs;
    if (fmt < 0) die("the new file must be .ffpfsc, .ffpfs, .ffpkg, .exfat or .pkg");
    bool force = false;
    for (int i = 4; i < argc; i++) force = force || _wcsicmp(argv[i], L"-force") == 0;
    if (GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES && !(fmt == kFmtPkg && force))
      die("%ls already exists%s", target.c_str(), fmt == kFmtPkg ? " (use -force to replace it)" : "");
    Opened o;
    if (!open_image(argv[2], o)) die("not a supported image: %ls", argv[2]);
    CMyComPtr<IInArchiveGetStream> gs;
    if (o.arc->QueryInterface(IID_IInArchiveGetStream, (void**)&gs) != S_OK) die("the source cannot be read file by file");
    UInt32 n = 0;
    o.arc->GetNumberOfItems(&n);
    const bool pkg = o.fmt == kFmtPkg;
    auto lower = [](std::wstring s) {
      CharLowerBuffW(s.data(), (DWORD)s.size());
      return s;
    };
    auto* cb = new UpdateCb;
    CMyComPtr<IArchiveUpdateCallback> c = cb;
    std::map<std::wstring, bool> have;
    size_t to_sys = 0, left = 0, shadowed = 0;
    u64 bytes = 0;
    auto add = [&](UInt32 i, const std::wstring& path) {
      std::wstring key = lower(path);
      bool d = prop_flag(o.arc, i, kpidIsDir);
      if (have.count(key)) {
        if (!d) shadowed++;
        return;
      }
      have[key] = true;
      UpItem it;
      it.path = path;
      it.dir = d;
      it.size = d ? 0 : prop_num(o.arc, i, kpidSize);
      it.mtime = prop_ft(o.arc, i, kpidMTime);
      if (!d) {
        it.from_arc = gs;
        it.from_index = i;
        bytes += it.size;
      }
      cb->items.push_back(it);
    };
    const std::wstring meta = L"pkg_metadata/";
    for (int pass = 0; pass < 2; pass++) {
      for (UInt32 i = 0; i < n; i++) {
        std::wstring p = prop_string(o.arc, i, kpidPath);
        std::replace(p.begin(), p.end(), L'\\', L'/');
        bool is_meta = pkg && (lower(p) + L"/").rfind(meta, 0) == 0;
        if (pass == 0) {
          if (!is_meta) add(i, p);
          continue;
        }
        if (!is_meta) continue;
        std::wstring rest = p.size() > meta.size() ? p.substr(meta.size()) : L"";
        if (rest.empty()) continue;
        std::wstring leaf = rest.substr(rest.find_last_of(L'/') == std::wstring::npos ? 0 : rest.find_last_of(L'/') + 1);
        std::wstring lr = lower(rest);
        if (leaf[0] == L'.' || lr == L"fih_header.bin" || lr == L"cnt_header.bin" || lr == L"imagedigs.dat") {
          if (!prop_flag(o.arc, i, kpidIsDir)) {
            printf("left out: %ls (package only)\n", p.c_str());
            left++;
          }
          continue;
        }
        if (!prop_flag(o.arc, i, kpidIsDir)) to_sys++;
        add(i, L"sce_sys/" + rest);
      }
    }
    size_t files = 0;
    for (auto& it : cb->items) files += it.dir ? 0 : 1;
    printf("%zu files, %llu bytes", files, (unsigned long long)bytes);
    if (pkg) printf("; %zu package metadata files into sce_sys, %zu left out, %zu already in the image", to_sys, left, shadowed);
    printf("\n");
    auto opts = parse_opts(argc, argv, 4);
    bool dry = false;
    for (auto k = opts.begin(); k != opts.end();)
      if (k->first == L"dry") { dry = true; k = opts.erase(k); } else ++k;
    if (fmt == kFmtPkg) return conv_to_pkg(target, cb->items, opts, dry);
    if (dry) {
      for (auto& it : cb->items)
        if (!it.dir) printf("%14llu  %ls\n", (unsigned long long)it.size, it.path.c_str());
      return 0;
    }
    int rc = run_update(target, (unsigned)fmt, nullptr, cb, opts);
    if (rc == 0) printf("wrote %ls\n", target.c_str());
    return rc;
  }
  if (cmd == L"a" || cmd == L"d") {
    Opened o;
    if (!open_image(argv[2], o)) die("not a supported image: %ls", argv[2]);
    UInt32 n = 0;
    o.arc->GetNumberOfItems(&n);
    auto* cb = new UpdateCb;
    CMyComPtr<IArchiveUpdateCallback> c = cb;
    std::vector<UpItem> added;
    std::vector<std::wstring> dels;
    if (cmd == L"a") {
      if (argc < 4) die("missing source dir");
      std::wstring dest = argc > 4 && argv[4][0] != L'-' ? argv[4] : L"";
      while (!dest.empty() && (dest.back() == L'/' || dest.back() == L'\\')) dest.pop_back();
      scan_dir(argv[3], dest, added);
    } else {
      for (int i = 3; i < argc; i++) {
        std::wstring p = argv[i];
        std::replace(p.begin(), p.end(), L'/', L'\\');
        dels.push_back(p);
      }
    }
    auto norm = [](std::wstring s) {
      std::replace(s.begin(), s.end(), L'/', L'\\');
      CharLowerBuffW(s.data(), (DWORD)s.size());
      return s;
    };
    std::map<std::wstring, bool> replaced;
    for (auto& a : added) replaced[norm(a.path)] = true;
    for (UInt32 i = 0; i < n; i++) {
      std::wstring p = prop_string(o.arc, i, kpidPath);
      std::wstring np = norm(p);
      bool del = false;
      for (auto& d : dels) {
        std::wstring nd = norm(d);
        if (np == nd || np.rfind(nd + L"\\", 0) == 0) del = true;
      }
      if (del || replaced.count(np)) continue;
      UpItem it;
      it.from_old = true;
      it.new_props = false;
      it.old_index = i;
      cb->items.push_back(it);
    }
    for (auto& a : added) cb->items.push_back(a);
    return run_update(argv[2], o.fmt, o.arc, cb, parse_opts(argc, argv, 4));
  }
  die("unknown command");
  return 2;
}
