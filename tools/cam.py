#!/usr/bin/env python3
"""Webcam on the phone screen, with manual exposure (the UEFI/kernel text is bright white and blooms on auto).

  python cam.py shot OUT.jpg [--exp E]               one upright frame
  python cam.py sweep DIR                            one frame per exposure -3..-11 (pick a value)
  python cam.py watch DIR SECS [--every S] [--exp E] a frame every S seconds for SECS seconds
Exposure E is DirectShow's log2(seconds) (-6 = 1/64 s); "auto" leaves auto exposure on.
Frames are rotated upright (CAM_ROT: cw = phone top to the left, ccw = top to the right).
"""
import argparse, os, sys, time
import cv2

DEV = int(os.environ.get('CAM_INDEX', '0'))
# how the phone lies under the camera: 'cw' (top to the left, the current setup) or 'ccw' (top to the right)
ROT = {'cw': cv2.ROTATE_90_CLOCKWISE, 'ccw': cv2.ROTATE_90_COUNTERCLOCKWISE}[os.environ.get('CAM_ROT', 'cw')]


def open_cam(exp):
    cap = cv2.VideoCapture(DEV, cv2.CAP_DSHOW)
    if not cap.isOpened():
        sys.exit('camera not available (open in another app?)')
    cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*'MJPG'))
    cap.set(cv2.CAP_PROP_FRAME_WIDTH, 1920)
    cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 1080)
    set_exp(cap, exp)
    return cap


def set_exp(cap, exp):
    if exp == 'auto':
        cap.set(cv2.CAP_PROP_AUTO_EXPOSURE, 0.75)
    else:
        cap.set(cv2.CAP_PROP_AUTO_EXPOSURE, 0.25)
        cap.set(cv2.CAP_PROP_EXPOSURE, float(exp))


def grab(cap, settle=0.8):
    t = time.time() + settle
    frame = None
    while time.time() < t or frame is None:  # drain the buffer so the frame is current and the setting applied
        ok, f = cap.read()
        if ok:
            frame = f
    return cv2.rotate(frame, ROT)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('mode', choices=['shot', 'sweep', 'watch'])
    ap.add_argument('out')
    ap.add_argument('secs', nargs='?', type=float, default=60)
    ap.add_argument('--exp', default=os.environ.get('CAM_EXP', '-7'))
    ap.add_argument('--every', type=float, default=2)
    a = ap.parse_args()
    if a.mode == 'shot':
        cap = open_cam(a.exp)
        cv2.imwrite(a.out, grab(cap, 1.5), [cv2.IMWRITE_JPEG_QUALITY, 92])
        print(a.out, 'exp', cap.get(cv2.CAP_PROP_EXPOSURE), 'auto', cap.get(cv2.CAP_PROP_AUTO_EXPOSURE))
    elif a.mode == 'sweep':
        os.makedirs(a.out, exist_ok=True)
        cap = open_cam('auto')
        cv2.imwrite(os.path.join(a.out, 'auto.jpg'), grab(cap, 1.5))
        for e in range(-3, -12, -1):
            set_exp(cap, e)
            cv2.imwrite(os.path.join(a.out, f'exp{e}.jpg'), grab(cap, 1.0))
            print(e, 'got', cap.get(cv2.CAP_PROP_EXPOSURE), 'auto', cap.get(cv2.CAP_PROP_AUTO_EXPOSURE))
    else:
        os.makedirs(a.out, exist_ok=True)
        exps = a.exp.split(',')  # several exposures: cycled frame by frame
        cap = open_cam(exps[0])
        t0 = time.time(); n = 0
        while time.time() - t0 < a.secs:
            e = exps[n % len(exps)]
            if len(exps) > 1:
                set_exp(cap, e)
            f = grab(cap, 0.4)
            n += 1
            cv2.imwrite(os.path.join(a.out, f'{n:03d}_{time.time() - t0:05.1f}s_e{e}.jpg'), f, [cv2.IMWRITE_JPEG_QUALITY, 90])
            nxt = t0 + n * a.every
            while time.time() < nxt:
                cap.grab()
        print(a.out, n, 'frames')
    cap.release()


if __name__ == '__main__':
    main()
