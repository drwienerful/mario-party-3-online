"""Zip the launcher for players: now np_package.py --online (kept so old notes still work).

python -I np_launcher_pack.py [ZIP]   (= python -I np_package.py --online [ZIP])
"""
import os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import np_package  # noqa: E402


def main():
    np_package.online_zip(sys.argv[1] if len(sys.argv) > 1 else None)


if __name__ == '__main__':
    main()
