// Included by menu_players.cpp. Read the packaged resource directly, without
// searching PATH or copying the WebM into each user's writable cache.
bool PrepareClip(std::filesystem::path& file) {
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::vector<char> path(size);
  if (_NSGetExecutablePath(path.data(), &size)) return false;
  file = std::filesystem::path(path.data()).parent_path().parent_path() /
         "Resources/branding" / std::to_string(kClip);
  return std::filesystem::is_regular_file(file);
}

struct Decoder {
  pid_t process = 0;
  int output = -1;

  ~Decoder() { Close(); }

  bool Open(const std::filesystem::path& file, unsigned frame) {
    const auto exe = file.parent_path().parent_path().parent_path() / "MacOS/menu-decoder";
    std::string args[] = {exe.string(), "-nostdin", "-v", "error", "-threads", "2",
                          "-ss", std::to_string(double(frame) / kFps), "-i", file.string(),
                          "-filter_complex", Filter(), "-f", "rawvideo", "pipe:1"};
    char* argv[std::size(args) + 1]{};
    for (size_t i = 0; i < std::size(args); ++i) argv[i] = args[i].data();
    int fds[2];
    if (pipe(fds)) return false;
    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (!error) {
      error = posix_spawn_file_actions_addclose(&actions, fds[0]);
      if (!error) error = posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
      if (!error) error = posix_spawn_file_actions_addclose(&actions, fds[1]);
      if (!error) error = posix_spawn(&process, exe.c_str(), &actions, nullptr, argv, *_NSGetEnviron());
      posix_spawn_file_actions_destroy(&actions);
    }
    close(fds[1]);
    if (error) {
      close(fds[0]);
      process = 0;
      REXLOG_WARN("[menu-players] cannot launch bundled decoder: {}", std::strerror(error));
      return false;
    }
    output = fds[0];
    return true;
  }

  bool Read(uint8_t* to) {
    for (size_t at = 0; at < kBytes;) {
      const ssize_t got = read(output, to + at, kBytes - at);
      if (got == -1 && errno == EINTR) continue;
      if (got <= 0) return false;
      at += size_t(got);
    }
    return true;
  }

  void Close() {
    if (!process) return;
    close(output);
    kill(process, SIGKILL);
    while (waitpid(process, nullptr, 0) == -1 && errno == EINTR) {}
    process = 0;
    output = -1;
  }
};
