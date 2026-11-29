"""Shared paths. Override with environment variables MP3_ROM / MP3_SYMS / MP3_DATASYMS."""
import os
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
ROM = os.environ.get('MP3_ROM', os.path.join(ROOT, '..', 'Mario Party 3 (U) [!].z64'))
SYMS = os.environ.get('MP3_SYMS', os.path.join(ROOT, 'syms', 'marioparty3.us.syms.toml'))
DATASYMS = os.environ.get('MP3_DATASYMS', os.path.join(ROOT, 'syms', 'marioparty3.us.datasyms.toml'))
