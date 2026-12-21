/* SPDX-License-Identifier: MIT
   Host helper of the cross-check: classify a regular file with WatariDiskClassify and print "<verdict> (<reason>)".
   Opens the file read-only; refuses /dev paths. */
#include <stdio.h>
#include <string.h>
#include <Library/WatariDiskClassifyLib.h>

static int ReadFile (void *Ctx, WDC_U64 Lba, WDC_U32 Count, void *Buf)
{
  FILE  *F = (FILE *)Ctx;

  if (fseek (F, (long)(Lba * 512), SEEK_SET) != 0) {
    return 1;
  }

  return fread (Buf, 512, Count, F) == Count ? 0 : 1;
}

static void One (const char *Path)
{
  static WDC_WORK     Work;
  FILE                *F;
  long                Size;
  WATARI_DISK_VERDICT V;
  WATARI_DISK_REASON  R = WdcOk;

  if (strncmp (Path, "/dev/", 5) == 0 || (F = fopen (Path, "rb")) == NULL) {
    printf ("ERROR cannot open\n");
    return;
  }

  fseek (F, 0, SEEK_END);
  Size = ftell (F);
  rewind (F);
  if (Size % 512 != 0) {
    printf ("DiskUnreadable (size not a multiple of 512)\n");
  } else {
    V = WatariDiskClassify (ReadFile, F, (WDC_U64)Size / 512, 512, &Work, &R);
    printf ("%s (%s)\n", WatariDiskVerdictName (V), WatariDiskReasonName (R));
  }

  fclose (F);
}

/* classify_file <image>          one file
   classify_file -                one path per line on stdin, one answer line each (the cross-check uses this) */
int main (int Argc, char **Argv)
{
  char  Line[4096];

  if (Argc != 2) {
    fprintf (stderr, "usage: classify_file <regular image file> | -\n");
    return 2;
  }

  if (strcmp (Argv[1], "-") != 0) {
    One (Argv[1]);
    return 0;
  }

  setvbuf (stdout, NULL, _IOLBF, 0);
  while (fgets (Line, sizeof Line, stdin) != NULL) {
    Line[strcspn (Line, "\n")] = 0;
    One (Line);
  }

  return 0;
}
