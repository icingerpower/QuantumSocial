"""Render a bounded, voiced test reel from a complete World3D manifest in an isolated folder."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'model/world3d'))


def audio(scene, path, voices):
    if not scene.get('dialogueText'):
        scene['voiceAudioPath'] = ''
        return 0
    existing = Path(scene.get('voiceAudioPath', ''))
    if existing.is_file():
        path = existing
    else:
        request = dict(outputPath=str(path), text=scene['dialogueText'], voiceId=voices[scene['speakerId']])
        subprocess.run([sys.executable, str(ROOT / 'model/videogen/story_dialogue.py'), 'world3d_speak'],
                       input=json.dumps(request), text=True, check=True, stdout=subprocess.PIPE)
    scene['voiceAudioPath'] = str(path)
    with wave.open(str(path)) as clip:
        return clip.getnframes() / clip.getframerate()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exporter', type=Path)
    parser.add_argument('manifest', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--shots', type=int, nargs='+', help='Zero-based scene indices in playback order')
    parser.add_argument('--seconds', default=30, type=float, help='Stop after completing this much dialogue and action')
    parser.add_argument('--fps', default=15, type=int)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--plan-only', action='store_true',
                       help='Check all shots without starting speech, Chromium or video encoding')
    modes.add_argument('--stills-only', action='store_true',
                       help='Render one reference PNG per named shot without speech or video encoding')
    args = parser.parse_args()
    if not 0 < args.seconds or not 1 <= args.fps <= 60:
        parser.error('Choose a positive duration and 1 to 60 fps')
    if args.stills_only and not args.shots:
        parser.error('Specify --shots for the stills to inspect')
    # Keep Chromium, speech synthesis and FFmpeg on one logical CPU for test reels.
    if hasattr(os, 'sched_getaffinity'):
        os.sched_setaffinity(0, {min(os.sched_getaffinity(0))})
    for key in ('OPENBLAS_NUM_THREADS', 'OMP_NUM_THREADS', 'MKL_NUM_THREADS'):
        os.environ[key] = '1'
    output = args.output.resolve()
    shots = json.loads(subprocess.check_output([args.exporter.resolve(), args.manifest.resolve()]))
    if args.shots and (min(args.shots) < 0 or max(args.shots) >= len(shots)
                       or len(set(args.shots)) != len(args.shots)):
        parser.error('Supply unique, zero-based scene indices from this story')
    output.mkdir(exist_ok=True, parents=True)
    state = json.loads(args.manifest.read_text())
    if args.plan_only:
        plan = []
        for i, payload in enumerate(shots):
            shot = payload['shot']
            plan.append(dict(index=i, scene=payload['scene']['sceneId'], room=payload['set']['type'],
                             outfits={p['id']: p['baseOutfit'] for p in payload['characters']},
                             insert=shot['detail'] if not payload['characters'] else None,
                             screen=shot.get('screen'), holder=shot.get('holder'),
                             timecodes=shot.get('timecodes', []), reason=shot.get('reviewReason', ''),
                             needs_review=shot.get('approximateInsert', False)))
        (output/'plan.json').write_text(json.dumps(plan, indent=2, ensure_ascii=False))
        print(len(plan), 'shots checked,', sum(p['needs_review'] for p in plan), 'approximate inserts')
        return
    from render_stage import render
    if args.stills_only:
        for i in args.shots:
            payload = shots[i]
            payload.update(width=432, height=768, fps=10, durationSec=.2, referenceOnly=True)
            payload['scene'].update(sceneId=f'shot_{i:03d}', voiceAudioPath='')
            frame = render(payload, output)
            print(i, payload['shot']['detail'], frame['startFrame'], flush=True)
        return
    voices = {}
    for i, person in enumerate(state['characters']):
        group = ['am_adam', 'bm_george'] if person['gender'] == 'male' else ['af_heart', 'af_sky', 'bf_emma']
        voices[person['id']] = person.get('voiceId') or group[i % len(group)]
    (output/'script.txt').write_text(state['title']+'\n\n'+state['refinedScript']+'\n')
    timeline = []
    time = 0
    with tempfile.TemporaryDirectory(dir=output) as temp:
        directory = Path(temp)
        for i in args.shots or range(len(shots)):
            if time >= args.seconds:
                break
            payload = shots[i]
            scene = payload['scene']
            name = 'shot_%03d' % i
            scene['sceneId'] = name
            duration = audio(scene, directory / (name+'.wav'), voices)
            payload.update(width=432, height=768, fps=args.fps,
                           durationSec=max(duration + .05, scene['targetDurationSec']))
            print(i, payload['set']['type'], payload['shot']['detail'], flush=True)
            result = render(payload, directory)
            span = result['durationSec']
            soundtrack = ['-i', scene['voiceAudioPath']] if duration else ['-f','lavfi','-i','anullsrc=r=48000:cl=stereo']
            subprocess.run(['ffmpeg','-loglevel','error','-filter_threads','1','-i', result['video'], *soundtrack,
                            '-af','apad','-ar','48000','-ac','2','-t',str(span),'-c:v','copy','-c:a','aac',
                            str(directory / (name+'.mp4'))],check=True)
            Path(result['startFrame']).replace(output / (name+'.png'))
            timeline.append(dict(index=i, start=round(time,2), name=name, line=scene['dialogueText'],
                                 action=scene['actionSummary'], detail=payload['shot']['detail']))
            time += span
        (directory/'list.txt').write_text(''.join(f"file {r['name']}.mp4\n" for r in timeline))
        subprocess.run(['ffmpeg','-loglevel','error','-y','-f','concat','-i',str(directory/'list.txt'),
                        '-c','copy','-movflags','+faststart',str(output/'preview.mp4')],check=True)
        (output/'timeline.json').write_text(json.dumps(timeline,indent=2,ensure_ascii=False))


if __name__ == '__main__':
    main()
