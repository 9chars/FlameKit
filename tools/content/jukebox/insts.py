import re
from sampler import Instrument
def piano_midi(b):
    return 21 + 2 * int(re.search(r'_(\d{3})\.wav', b).group(1))
def load():
    I = {}
    I['violins'] = Instrument('violins', 'Strings/Violin Section/susVib/*.wav', attack=0.06, release=0.35, gain=0.9, pan=-0.45, reverb=0.45, name_octave_shift=1)
    I['violas'] = Instrument('violas', 'Strings/Viola Section/susvib/*.wav', attack=0.06, release=0.35, gain=0.8, pan=0.1, reverb=0.45, name_octave_shift=1)
    I['cellos'] = Instrument('cellos', 'Strings/Cello Section/susvib/*.wav', attack=0.06, release=0.35, gain=0.85, pan=0.4, reverb=0.4, name_octave_shift=1)
    I['vln_pizz'] = Instrument('vln_pizz', 'Strings/Violin Section/Pizz/*.wav', sustain=False, release=0, gain=0.8, pan=-0.35, reverb=0.35, name_octave_shift=1)
    I['bass'] = Instrument('bass', 'Strings/Solo Contrabass/Pizz/*.wav', sustain=False, release=0, gain=1.0, pan=0.15, reverb=0.2, name_octave_shift=1)
    I['harp'] = Instrument('harp', 'Strings/Harp/*.wav', vel_re=None, sustain=False, release=0, gain=0.7, pan=-0.2, reverb=0.4)
    I['glock'] = Instrument('glock', 'Percussion/Glock/*.wav', vel_re=None, sustain=False, release=0, gain=0.55, pan=0.35, reverb=0.45, max_shift=7, name_octave_shift=1)
    I['piano'] = Instrument('piano', 'Keys/Upright Piano/*.wav', vel_re=r'dyn(\d)', midi_of=piano_midi, sustain=False, release=0.25, gain=0.8, pan=0.05, reverb=0.3)
    I['flute'] = Instrument('flute', 'Woodwinds/Flute/susvib/*.wav', attack=0.03, release=0.25, gain=0.85, pan=-0.1, reverb=0.4, name_octave_shift=1)
    I['clarinet'] = Instrument('clarinet', 'Woodwinds/Clarinet/susLong/*.wav', attack=0.02, release=0.2, gain=0.8, pan=0.2, reverb=0.35, name_octave_shift=1)
    I['oboe'] = Instrument('oboe', 'Woodwinds/Oboe/Vib/*.wav', attack=0.02, release=0.2, gain=0.75, pan=0.25, reverb=0.35, name_octave_shift=1)
    I['horn'] = Instrument('horn', 'Brass/F Horn/sus/*.wav', attack=0.03, release=0.3, gain=0.8, pan=0.3, reverb=0.45, name_octave_shift=1, max_shift=4)
    I['trumpet'] = Instrument('trumpet', 'Brass/Trumpet/sus/*.wav', attack=0.02, release=0.2, gain=0.75, pan=-0.15, reverb=0.35, name_octave_shift=1)
    I['trombone'] = Instrument('trombone', 'Brass/Tenor Trombone/sus/*.wav', attack=0.03, release=0.25, gain=0.75, pan=0.35, reverb=0.4, name_octave_shift=1)
    I['tuba'] = Instrument('tuba', 'Brass/Tuba/sus/*.wav', attack=0.03, release=0.25, gain=0.8, pan=0.2, reverb=0.3, name_octave_shift=1)
    I['triangle'] = Instrument('triangle', "VSCO 1 Percussion/varMetal/triangle/*/triangle*_hit_m[pf].wav", pitched=False, vel_re=None, sustain=False, release=0, gain=0.4, pan=0.4, reverb=0.4)
    I['shaker'] = Instrument('shaker', "VSCO 1 Percussion/varWood/Camo's Shaker/*.wav", pitched=False, vel_re=None, sustain=False, release=0, gain=0.5, pan=0.3, reverb=0.2)
    I['snare'] = Instrument('snare', 'VSCO 1 Percussion/drums/snare/drum1/snare1_mp_[12].wav', pitched=False, vel_re=None, sustain=False, release=0, gain=0.45, pan=0.05, reverb=0.3)
    I['kick'] = Instrument('kick', 'VSCO 1 Percussion/drums/bass/bdrum_f_*.wav', pitched=False, vel_re=None, sustain=False, release=0, gain=0.7, pan=0.0, reverb=0.2)
    I['belltree'] = Instrument('belltree', 'Percussion/BellTree*.wav', pitched=False, vel_re=None, sustain=False, release=0, gain=0.35, pan=-0.3, reverb=0.5)
    return I
