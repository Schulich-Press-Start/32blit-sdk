import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import blit_tools


class DevPanel(unittest.TestCase):
    def test_every_start_passes_the_panel(self):
        """The first start and the restart after a rebuild open the same panel."""
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'game.exe'
            exe.write_bytes(b'game')
            commands = []

            def start(game):
                commands.append(game.command)
                game.process = mock.Mock()
                # The first game runs until the rebuilt one replaces it; the second exits at once.
                game.process.poll.side_effect = (lambda: None) if len(commands) == 1 else (lambda: 0)
                if len(commands) == 1:
                    exe.write_bytes(b'rebuilt game')

            with mock.patch.object(blit_tools, 'build', return_value=True), \
                    mock.patch.object(blit_tools, 'save_snapshot', return_value=None), \
                    mock.patch.object(blit_tools.Game, 'start', start):
                blit_tools.main(['dev', '--build-dir', folder, '--target', 'game', '--exe', str(exe),
                                 '--project-dir', folder, '--panel', '640x480'])
            self.assertEqual(len(commands), 2)
            for command in commands:
                self.assertEqual(command[command.index('--panel') + 1], '640x480')


if __name__ == '__main__':
    unittest.main()
