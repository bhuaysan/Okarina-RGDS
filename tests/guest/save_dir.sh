# save_dir <program name> <source>: prints a fresh save directory for the program, made as
# its source asks (// save-file, save-link, save-fifo). Sourced by run.sh and run-one.sh.
save_dir() {  # <program name> <source>: prints the directory
  mkdir -p "$FIX/save" && rm -rf "$FIX/save/$1"
  sf=$(sed -n 's|^// save-file: ||p' "$2" | head -n 1)
  if [ -n "$sf" ]; then mkdir -p "$FIX/save/$1/savedata" && printf '%s\n' "$sf" >"$FIX/save/$1/savedata/read.bin"; fi
  # "// save-link: <name>" plants a symlink savedata/<name> -> read.bin, "// save-fifo: <name>"
  # a FIFO: things only the host can make, which the guest must not follow or wait on.
  sl=$(sed -n 's|^// save-link: ||p' "$2" | head -n 1)
  if [ -n "$sl" ]; then mkdir -p "$FIX/save/$1/savedata" && ln -s read.bin "$FIX/save/$1/savedata/$sl"; fi
  sp=$(sed -n 's|^// save-fifo: ||p' "$2" | head -n 1)
  if [ -n "$sp" ]; then mkdir -p "$FIX/save/$1/savedata" && mkfifo "$FIX/save/$1/savedata/$sp"; fi
  echo "$FIX/save/$1"
}
