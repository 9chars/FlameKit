// Minimal Windows definitions for testing game_types.cpp on Linux (the exe mapped at its own image base).
#pragma once
#include <cstdint>
#include <cstddef>
typedef uint16_t WORD; typedef uint32_t DWORD; typedef uint8_t BYTE; typedef uint64_t ULONGLONG;
struct IMAGE_DOS_HEADER { WORD e_magic; WORD pad[29]; int32_t e_lfanew; };
struct IMAGE_FILE_HEADER { WORD Machine, NumberOfSections; DWORD TimeDateStamp, PointerToSymbolTable, NumberOfSymbols; WORD SizeOfOptionalHeader, Characteristics; };
struct IMAGE_OPTIONAL_HEADER64 { WORD Magic; BYTE a, b; DWORD SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData, AddressOfEntryPoint, BaseOfCode; ULONGLONG ImageBase; DWORD SectionAlignment, FileAlignment; WORD v[6]; DWORD Win32VersionValue, SizeOfImage; };
struct IMAGE_NT_HEADERS64 { DWORD Signature; IMAGE_FILE_HEADER FileHeader; IMAGE_OPTIONAL_HEADER64 OptionalHeader; };
struct IMAGE_SECTION_HEADER { BYTE Name[8]; union { DWORD VirtualSize; } Misc; DWORD VirtualAddress, SizeOfRawData, PointerToRawData, a, b; WORD c, d; DWORD Characteristics; };
#define IMAGE_SCN_MEM_READ 0x40000000u
#define IMAGE_FIRST_SECTION(nt) ((const IMAGE_SECTION_HEADER*)((const uint8_t*)&(nt)->OptionalHeader + (nt)->FileHeader.SizeOfOptionalHeader))
extern const void* g_test_base;
inline const void* GetModuleHandleW(const void*) { return g_test_base; }
