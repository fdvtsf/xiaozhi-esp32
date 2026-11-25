import os
import pathlib
import shlex
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


class ConversationModeTests(unittest.TestCase):
    def test_aec_off_disables_realtime_paths_without_changing_preference(self):
        source = (ROOT / "main/application.cc").read_text(encoding="utf-8")
        self.assertIn("aec_mode_ != kAecOff && GetConversationMode() == ConversationMode::Natural", source)
        self.assertIn("GetDefaultListeningMode() != kListeningModeRealtime ||", source)
        self.assertIn("GetDefaultListeningMode() == kListeningModeRealtime))", source)
        self.assertEqual(source.count("EnableVoiceProcessing(GetDefaultListeningMode() == kListeningModeRealtime,"), 2)
        self.assertNotIn("EnableVoiceProcessing(mode == ConversationMode::Natural", source)

    def test_executable_policy(self):
        compiler = shlex.split(os.environ.get("CXX", "c++"), posix=False)
        if not shutil.which(compiler[0]):
            self.skipTest("Set CXX to a host C++ compiler")
        with tempfile.TemporaryDirectory() as directory:
            output = pathlib.Path(directory) / "policy.exe"
            subprocess.run(compiler + ["-std=c++17", str(ROOT / "scripts/tests/conversation_policy_test.cc"),
                                      "-o", str(output)], check=True, timeout=180)
            result = subprocess.run([str(output)], check=True, capture_output=True, text=True)
            self.assertIn("9 conversation policy assertions passed", result.stdout)

    def test_aec_fixed_on_and_playback_hooks_removed(self):
        source = (ROOT / "main/audio/engines/afe_audio_engine.cc").read_text(encoding="utf-8")
        self.assertIn("ConversationPolicy::NeedsAec(true, enable_aec)", source)
        self.assertIn("AEC policy=FIXED_ON; runtime=1", source)
        self.assertIn("afe_iface_->enable_aec(afe_data_);\n        applied_aec_ = true;", source)
        for path in ("main/audio/engines/afe_audio_engine.h", "main/audio/audio_engine.h",
                     "main/audio/audio_service.cc"):
            text = (ROOT / path).read_text(encoding="utf-8")
            self.assertNotIn("SetPlaybackActive", text)
            self.assertNotIn("last_output_ms_", text)

    def test_mode_switch_keeps_session(self):
        source = (ROOT / "main/application.cc").read_text(encoding="utf-8")
        setter = source.split("bool Application::SetConversationMode(", 1)[1].split("#endif", 1)[0]
        self.assertNotIn("CloseAudioChannel", setter)
        self.assertNotIn("Reboot", setter)
        self.assertIn("nvs_commit", setter)
        self.assertIn("false);", setter)
        self.assertIn("interruption_vad_seen_.load()", source)
        self.assertIn("ConversationPolicy::CanInterrupt", source)
        self.assertIn("interruption_vad_seen_ = false", source)

    def test_bss_and_mmr_preserved(self):
        source = (ROOT / "main/audio/engines/afe_audio_engine.cc").read_text(encoding="utf-8")
        self.assertIn('input_format == "MMR"', source)
        self.assertIn("afe_config->se_init = true", source)
        self.assertNotIn("disable_se(", source)
        self.assertIn("std::try_to_lock", source)

    def test_default_and_tool(self):
        source = (ROOT / "main/application.cc").read_text(encoding="utf-8")
        self.assertIn('GetInt("mode", 0)', source)
        board = (ROOT / "main/boards/waveshare/holomate-waveshare-s3-lcd-1.3/holomate_waveshare_board.cc").read_text(encoding="utf-8")
        self.assertIn("self.audio.set_conversation_mode", board)
        self.assertIn("server_capability_verified", board)
