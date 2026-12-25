cask "typewriterdaemon" do
  version "0.3.0"
  sha256 :no_check

  url "https://github.com/kcenon/typewriterd/releases/download/v#{version}/TypewriterDaemon-#{version}-macos-universal.dmg"
  name "TypewriterDaemon"
  desc "Low-latency privacy-preserving mechanical keyboard and typewriter sound daemon"
  homepage "https://github.com/kcenon/typewriterd"

  depends_on macos: ">= :ventura"

  app "TypewriterDaemon.app"
  binary "#{appdir}/TypewriterDaemon.app/Contents/MacOS/typewriterctl"

  caveats <<~EOS
    If macOS shows an unverified-developer prompt for an unsigned release, clear quarantine once:
      xattr -dr com.apple.quarantine #{appdir}/TypewriterDaemon.app

    Grant Input Monitoring permission in:
      System Settings > Privacy & Security > Input Monitoring
  EOS

  zap trash: [
    "~/Library/Application Support/typewriterd",
    "~/Library/Logs/typewriterd",
    "~/.config/typewriterd",
  ]
end
