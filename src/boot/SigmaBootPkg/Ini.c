#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Uefi.h>

#include <Boot.h>
#include <File.h>
#include <Ini.h>

typedef enum {
  KEY,
  VAL,
  COMMENT,
} INI_CUR;

STATIC VOID
IniParseLine (
  INI_INFO  *Ini,
  CHAR8     *Line
  )
{
  CHAR8    *Pointer    = Line;
  CHAR8    *KeyStart   = Pointer;
  CHAR8    *ValueStart = NULL;
  UINT64   KeyLength   = 0;
  UINT64   ValueLength = 0;
  INI_CUR  Current     = KEY;
  BOOLEAN  InSentences = FALSE;

  while (*Pointer != '\n' && *Pointer != '\0') {
    if (Current == COMMENT) {
      goto Summary;
    }

    switch (*Pointer) {
      case ' ':
        if (InSentences) {
          if (Current == VAL) {
            ValueLength++;
          }
        } else {
          if (Current == KEY) {
            KeyStart++;
          } else if (Current == VAL) {
            ValueStart++;
          }
        }
        break;

      case '=':
        if (Current == KEY) {
          InSentences = FALSE;
          Current     = VAL;
          ValueStart  = Pointer + 1;
        }
        break;

      /* Check if it is the sign of comments */
      case '#':
        Current = COMMENT;
        break;
      case ';':
        Current = COMMENT;
        break;

      default:
        InSentences = TRUE;
        if (Current == KEY) {
          KeyLength++;
        } else if (Current == VAL) {
          ValueLength++;
        }
    }

    Pointer++;
  }

Summary:
  if (KeyLength == 0) {
    return;
  }

  if (ValueLength == 0) {
    ValueStart  = "NULL";
    ValueLength = AsciiStrLen (ValueStart);
  } else {
    while (ValueStart[ValueLength - 1] == ' ' && ValueLength > 0) {
      ValueLength--;
    }
  }

  KV_TABLE  *New = AllocateZeroPool (sizeof (KV_TABLE));

  New->Key = AllocateZeroPool (KeyLength + 1);
  CopyMem (New->Key, KeyStart, KeyLength);
  New->Key[KeyLength] = '\0';

  New->Value = AllocatePool (ValueLength + 1);
  CopyMem (New->Value, ValueStart, ValueLength);
  New->Value[ValueLength] = '\0';

  New->Next = Ini->Kvs;
  Ini->Kvs  = New;
  Ini->Count++;
}

EFI_STATUS
IniLoad (
  IN CHAR16     *Path,
  OUT INI_INFO  *IniInfo
  )
{
  CHAR8              *IniRaw;
  UINTN              Len;
  EFI_FILE_PROTOCOL  *File;

  if ((IniInfo == NULL) || (Path == NULL)) {
    Print (L"Invalid parameters - IniInfo = %p, Path = %p\n", (VOID *)IniInfo, (VOID *)Path);
    return EFI_INVALID_PARAMETER;
  }

  /* Basic init */
  IniInfo->Count = 0;
  IniInfo->Kvs   = NULL;

  ERR_RETS (FileOpen (Path, O_READ, &File));
  ERR_RETS (FileAutoRead (File, (VOID **)&IniRaw, NULL));

  Len = AsciiStrLen (IniRaw);

  for (UINTN i = 0; i < Len; i++) {
    if ((IniRaw[i] == '\n') || (i == 0)) {
      IniParseLine (IniInfo, &IniRaw[i + (i == 0 ? 0 : 1)]);
    }
  }

  FreePool (IniRaw);
  DEBUG ((DEBUG_INFO, "[ OK ] Loaded all valid expressions\n"));

  return EFI_SUCCESS;
}

CHAR8 *
IniGet (
  INI_INFO  *Ini,
  CHAR8     *Key
  )
{
  KV_TABLE  *Kv = Ini->Kvs;

  for (UINTN i = 0; i < Ini->Count && Kv != NULL; i++) {
    if (AsciiStrCmp (Kv->Key, Key) == 0) {
      return Kv->Value;
    }

    Kv = Kv->Next;
  }

  return NULL;
}

EFI_STATUS
IniGetStringChar16S (
  IN INI_INFO  *Ini,
  IN CHAR8     *Key,
  IN CHAR8     *Default,
  OUT CHAR16   **String
  )
{
  EFI_STATUS  Status;
  UINTN       Len;
  CHAR8       *Value;

  Value = IniGet (Ini, Key);
  if ((Value == NULL) || (AsciiStrCmp (Value, "NULL") == 0)) {
    if (Default == NULL) {
      return EFI_NOT_FOUND;
    }

    Value = Default;
  }

  Len = AsciiStrLen (Value);

  *String = NULL;
  Status  = gBS->AllocatePool (
                   EfiLoaderData,
                   (Len + 1) * sizeof (CHAR16),
                   (VOID **)String
                   );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = AsciiStrToUnicodeStrS (Value, *String, Len + 1);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return EFI_SUCCESS;
}

CHAR16 *
IniGetStringChar16 (
  IN INI_INFO  *Ini,
  IN CHAR8     *Key,
  IN CHAR8     *Default
  )
{
  CHAR16  *String;

  if (EFI_ERROR (IniGetStringChar16S (Ini, Key, Default, &String))) {
    Print (L"Unable to get string from key %a,use the default - %a\n", Key, Default);
  } else {
    DEBUG (
      (DEBUG_INFO, "[ OK ] Get string from key %a - %s\n", Key, String));
  }

  return String;
}

EFI_STATUS
IniGetNumUint64S (
  IN INI_INFO  *Ini,
  IN CHAR8     *Key,
  IN UINT64    Default,
  OUT UINT64   *Number
  )
{
  CHAR8  *Value = IniGet (Ini, Key);

  if ((Value == NULL) || (AsciiStrCmp (Value, "NULL") == 0)) {
    *Number = Default;
    return EFI_NOT_FOUND;
  }

  if ((Value[0] == '0') && ((Value[1] == 'x') || (Value[2] == 'X'))) {
    *Number = AsciiStrHexToUint64 (Value);
  } else {
    *Number = AsciiStrDecimalToUint64 (Value);
  }

  return EFI_SUCCESS;
}

UINT64
IniGetNumUint64 (
  IN INI_INFO  *Ini,
  IN CHAR8     *Key,
  IN UINT64    Default
  )
{
  UINT64  Number = 0;

  if (EFI_ERROR (IniGetNumUint64S (Ini, Key, Default, &Number))) {
    Print (L"Unable to get number from key %a,use the default - %llu\n", Key, Number);
  } else {
    DEBUG ((
      DEBUG_INFO,
      "[ OK ] Get number from key %a - %llu\n",
      Key,
      Number
      ));
  }

  return Number;
}
