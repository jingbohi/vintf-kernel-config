#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <string>

#include "zygisk.hpp"

namespace {

constexpr const char *kTag = "VintfZygisk";

// libvintf.so calls this through its PLT:
// bool android::base::ReadFileToString(const std::string&, std::string*, bool)
constexpr const char *kReadFileToStringSym =
    "_ZN7android4base16ReadFileToStringERKNSt3__112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPS7_b";

#if defined(__aarch64__)
constexpr uint32_t kJumpSlotReloc = R_AARCH64_JUMP_SLOT;
#define VINTF_ELF_R_SYM ELF64_R_SYM
#define VINTF_ELF_R_TYPE ELF64_R_TYPE
#elif defined(__arm__)
constexpr uint32_t kJumpSlotReloc = R_ARM_JUMP_SLOT;
#define VINTF_ELF_R_SYM ELF32_R_SYM
#define VINTF_ELF_R_TYPE ELF32_R_TYPE
#else
#error "Unsupported architecture"
#endif

extern "C" {
extern const unsigned char vintf_xml_3_start[];
extern const unsigned char vintf_xml_3_end[];
extern const unsigned char vintf_xml_4_start[];
extern const unsigned char vintf_xml_4_end[];
extern const unsigned char vintf_xml_5_start[];
extern const unsigned char vintf_xml_5_end[];
extern const unsigned char vintf_xml_6_start[];
extern const unsigned char vintf_xml_6_end[];
extern const unsigned char vintf_xml_7_start[];
extern const unsigned char vintf_xml_7_end[];
}

struct XmlBlob {
  const char *path;
  const unsigned char *start;
  const unsigned char *end;
};

constexpr XmlBlob kBlobs[] = {
    {"/system/etc/vintf/compatibility_matrix.3.xml", vintf_xml_3_start, vintf_xml_3_end},
    {"/system/etc/vintf/compatibility_matrix.4.xml", vintf_xml_4_start, vintf_xml_4_end},
    {"/system/etc/vintf/compatibility_matrix.5.xml", vintf_xml_5_start, vintf_xml_5_end},
    {"/system/etc/vintf/compatibility_matrix.6.xml", vintf_xml_6_start, vintf_xml_6_end},
    {"/system/etc/vintf/compatibility_matrix.7.xml", vintf_xml_7_start, vintf_xml_7_end},
};

using ReadFileToStringFn = bool (*)(const std::string &, std::string *, bool);

std::atomic<bool> g_hooked{false};
std::atomic<ReadFileToStringFn> g_orig_read_file_to_string{nullptr};

void log_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

void log_error(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  __android_log_vprint(ANDROID_LOG_ERROR, kTag, fmt, ap);
  va_end(ap);
}

const XmlBlob *find_blob(const char *path) {
  for (const auto &blob : kBlobs) {
    if (std::strcmp(path, blob.path) == 0) return &blob;
  }
  return nullptr;
}

bool hook_read_file_to_string(const std::string &path, std::string *content, bool follow_links) {
  if (content != nullptr) {
    const XmlBlob *blob = find_blob(path.c_str());
    if (blob != nullptr) {
      content->assign(reinterpret_cast<const char *>(blob->start),
                      static_cast<size_t>(blob->end - blob->start));
      return true;
    }
  }

  ReadFileToStringFn orig = g_orig_read_file_to_string.load(std::memory_order_acquire);
  if (orig != nullptr) return orig(path, content, follow_links);
  return false;
}

struct LibInfo {
  uintptr_t elf_base = 0;
  uintptr_t image_end = 0;
  const ElfW(Dyn) *dynamic = nullptr;
  size_t dynamic_count = 0;
  bool found = false;
};

int find_libvintf_cb(struct dl_phdr_info *info, size_t, void *data) {
  auto *out = static_cast<LibInfo *>(data);
  if (info->dlpi_name == nullptr || info->dlpi_name[0] == '\0') return 0;

  const char *base = std::strrchr(info->dlpi_name, '/');
  base = (base != nullptr) ? base + 1 : info->dlpi_name;
  if (std::strcmp(base, "libvintf.so") != 0) return 0;

  uintptr_t elf_base = info->dlpi_addr;
  uintptr_t image_end = 0;
  const ElfW(Dyn) *dynamic = nullptr;
  size_t dynamic_count = 0;

  for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
    const ElfW(Phdr) &ph = info->dlpi_phdr[i];
    if (ph.p_type == PT_LOAD) {
      if (ph.p_offset == 0) elf_base = info->dlpi_addr + ph.p_vaddr;
      const uintptr_t end = info->dlpi_addr + ph.p_vaddr + ph.p_memsz;
      if (end > image_end) image_end = end;
    } else if (ph.p_type == PT_DYNAMIC) {
      dynamic = reinterpret_cast<const ElfW(Dyn) *>(info->dlpi_addr + ph.p_vaddr);
      dynamic_count = ph.p_memsz / sizeof(ElfW(Dyn));
    }
  }

  if (dynamic == nullptr || dynamic_count == 0 || image_end <= elf_base) return 0;

  out->elf_base = elf_base;
  out->image_end = image_end;
  out->dynamic = dynamic;
  out->dynamic_count = dynamic_count;
  out->found = true;
  return 1;
}

uintptr_t normalize_dynamic_ptr(const LibInfo &lib, uintptr_t value) {
  if (value >= lib.elf_base && value < lib.image_end) return value;
  return lib.elf_base + value;
}

// Resolve the GOT slot for ReadFileToString from libvintf's own relocation
// tables instead of hardcoding an address, so the module keeps working across
// libvintf updates and across 32-bit and 64-bit zygotes.
bool find_read_file_to_string_got(const LibInfo &lib, uintptr_t *got_offset) {
  uintptr_t symtab = 0;
  uintptr_t strtab = 0;
  uintptr_t jmprel = 0;
  size_t pltrelsz = 0;
  uintptr_t pltrel = 0;

  for (size_t i = 0; i < lib.dynamic_count; ++i) {
    const ElfW(Dyn) &d = lib.dynamic[i];
    if (d.d_tag == DT_NULL) break;
    switch (d.d_tag) {
      case DT_SYMTAB:
        symtab = normalize_dynamic_ptr(lib, static_cast<uintptr_t>(d.d_un.d_ptr));
        break;
      case DT_STRTAB:
        strtab = normalize_dynamic_ptr(lib, static_cast<uintptr_t>(d.d_un.d_ptr));
        break;
      case DT_JMPREL:
        jmprel = normalize_dynamic_ptr(lib, static_cast<uintptr_t>(d.d_un.d_ptr));
        break;
      case DT_PLTRELSZ:
        pltrelsz = static_cast<size_t>(d.d_un.d_val);
        break;
      case DT_PLTREL:
        pltrel = static_cast<uintptr_t>(d.d_un.d_val);
        break;
      default:
        break;
    }
  }

  if (symtab == 0 || strtab == 0 || jmprel == 0 || pltrelsz == 0) return false;

  const auto *symbols = reinterpret_cast<const ElfW(Sym) *>(symtab);
  const char *strings = reinterpret_cast<const char *>(strtab);

  if (pltrel == DT_RELA) {
    const size_t count = pltrelsz / sizeof(ElfW(Rela));
    const auto *relas = reinterpret_cast<const ElfW(Rela) *>(jmprel);
    for (size_t i = 0; i < count; ++i) {
      const ElfW(Addr) info = relas[i].r_info;
      if (VINTF_ELF_R_TYPE(info) != kJumpSlotReloc) continue;
      const size_t sym_index = static_cast<size_t>(VINTF_ELF_R_SYM(info));
      const char *name = strings + symbols[sym_index].st_name;
      if (std::strcmp(name, kReadFileToStringSym) == 0) {
        *got_offset = static_cast<uintptr_t>(relas[i].r_offset);
        return true;
      }
    }
  } else if (pltrel == DT_REL) {
    const size_t count = pltrelsz / sizeof(ElfW(Rel));
    const auto *rels = reinterpret_cast<const ElfW(Rel) *>(jmprel);
    for (size_t i = 0; i < count; ++i) {
      const ElfW(Addr) info = rels[i].r_info;
      if (VINTF_ELF_R_TYPE(info) != kJumpSlotReloc) continue;
      const size_t sym_index = static_cast<size_t>(VINTF_ELF_R_SYM(info));
      const char *name = strings + symbols[sym_index].st_name;
      if (std::strcmp(name, kReadFileToStringSym) == 0) {
        *got_offset = static_cast<uintptr_t>(rels[i].r_offset);
        return true;
      }
    }
  }

  return false;
}

// ReZygisk's PLT-hook API backs up and later restores the whole RELRO VMA of a
// target library, which would wipe a GOT entry patched through that API.
// Patching libvintf's GOT directly avoids that restoration and stays in place
// for the lifetime of the process.
void install_hook() {
  if (g_hooked.load(std::memory_order_acquire)) return;

  LibInfo lib;
  dl_iterate_phdr(find_libvintf_cb, &lib);
  if (!lib.found) {
    log_error("libvintf.so not found; pid=%d", getpid());
    return;
  }

  uintptr_t got_offset = 0;
  if (!find_read_file_to_string_got(lib, &got_offset)) {
    log_error("ReadFileToString JUMP_SLOT not found; pid=%d", getpid());
    return;
  }

  auto **got_slot = reinterpret_cast<void **>(lib.elf_base + got_offset);
  void *const hook_addr = reinterpret_cast<void *>(&hook_read_file_to_string);
  void *const got_before = *got_slot;

  if (got_before == hook_addr) {
    g_hooked.store(true, std::memory_order_release);
    return;
  }

  // libvintf is linked with BIND_NOW, so the GOT entry is already resolved.
  // Chain to the existing value if another module patched it before us; fall
  // back to dlsym if the slot is still empty.
  void *orig = got_before;
  if (orig == nullptr || orig == hook_addr) {
    void *resolved = dlsym(RTLD_DEFAULT, kReadFileToStringSym);
    if (resolved != nullptr && resolved != hook_addr) orig = resolved;
  }
  if (orig == nullptr || orig == hook_addr) {
    log_error("cannot resolve original ReadFileToString; pid=%d", getpid());
    return;
  }

  g_orig_read_file_to_string.store(reinterpret_cast<ReadFileToStringFn>(orig),
                                   std::memory_order_release);

  const long page_size_long = sysconf(_SC_PAGESIZE);
  if (page_size_long <= 0) {
    g_orig_read_file_to_string.store(nullptr, std::memory_order_release);
    log_error("invalid page size; pid=%d", getpid());
    return;
  }
  const size_t page_size = static_cast<size_t>(page_size_long);
  const uintptr_t page = reinterpret_cast<uintptr_t>(got_slot) & ~(page_size - 1);

  if (mprotect(reinterpret_cast<void *>(page), page_size, PROT_READ | PROT_WRITE) != 0) {
    g_orig_read_file_to_string.store(nullptr, std::memory_order_release);
    log_error("mprotect RW failed; pid=%d page=%p", getpid(), reinterpret_cast<void *>(page));
    return;
  }

  *got_slot = hook_addr;
  __builtin___clear_cache(reinterpret_cast<char *>(got_slot),
                          reinterpret_cast<char *>(got_slot) + sizeof(void *));
  const bool patched = (*got_slot == hook_addr);
  mprotect(reinterpret_cast<void *>(page), page_size, PROT_READ);

  if (!patched) {
    g_orig_read_file_to_string.store(nullptr, std::memory_order_release);
    log_error("GOT patch did not stick; pid=%d", getpid());
    return;
  }

  g_hooked.store(true, std::memory_order_release);
}

class VintfZygiskModule : public zygisk::ModuleBase {
 public:
  void postAppSpecialize(const zygisk::AppSpecializeArgs *) override { install_hook(); }
  void postServerSpecialize(const zygisk::ServerSpecializeArgs *) override { install_hook(); }
};

}  // namespace

REGISTER_ZYGISK_MODULE(VintfZygiskModule)
