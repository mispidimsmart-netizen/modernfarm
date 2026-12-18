import { useState } from 'react';
import { Loader2 } from 'lucide-react';
import { useAuth } from '@/context/AuthContext';
import { useFarmContext } from '@/context/FarmContext';
import { useSheds, useAddShed } from '@/hooks/useSheds';
import { supabase } from '@/integrations/supabase/client';
import { Button } from '@/components/ui/button';
import { Input } from '@/components/ui/input';
import { Label } from '@/components/ui/label';
import { Select, SelectContent, SelectItem, SelectTrigger, SelectValue } from '@/components/ui/select';
import { useToast } from '@/hooks/use-toast';
import { SETUP_AUTOMATION_PROFILES } from '@/data/setupWizardOptions';

export function StepFarmCreate({ onComplete }: { onComplete: () => void }) {
  const { language } = useAuth();
  const { farms, selectedFarmId } = useFarmContext();
  const currentFarm = farms.find(f => f.id === selectedFarmId);

  // Farm already created by trigger
  return (
    <div className="space-y-4">
      <div className="rounded-2xl bg-primary/5 border border-primary/20 p-6 text-center">
        <span className="text-5xl">🏠</span>
        <h3 className="mt-3 text-lg font-bold text-foreground">
          {language === 'bn' ? 'খামার তৈরি হয়েছে!' : 'Farm Created!'}
        </h3>
        <p className="mt-1 text-sm text-muted-foreground">
          {currentFarm?.name || 'আমার ফার্ম'}
        </p>
      </div>
      <Button onClick={onComplete} className="w-full h-12 text-base rounded-xl">
        {language === 'bn' ? 'পরবর্তী ধাপ →' : 'Next Step →'}
      </Button>
    </div>
  );
}

export function StepAddShed({ onComplete }: { onComplete: () => void }) {
  const { language } = useAuth();
  const { data: sheds } = useSheds();
  const addShed = useAddShed();
  const [shedName, setShedName] = useState('');
  const [capacity, setCapacity] = useState('1000');

  const hasSheds = sheds && sheds.length > 0;

  const handleAdd = async () => {
    if (!shedName.trim()) return;
    await addShed.mutateAsync({
      name: shedName,
      name_en: shedName,
      bird_capacity: parseInt(capacity) || 1000,
    });
    onComplete();
  };

  if (hasSheds) {
    return (
      <div className="space-y-4">
        <div className="rounded-2xl bg-primary/5 border border-primary/20 p-6 text-center">
          <span className="text-5xl">🏗️</span>
          <h3 className="mt-3 text-lg font-bold text-foreground">
            {language === 'bn' ? `${sheds.length}টি শেড আছে` : `${sheds.length} shed(s) exist`}
          </h3>
          {sheds.map(s => (
            <p key={s.id} className="text-sm text-muted-foreground">{s.name}</p>
          ))}
        </div>
        <Button onClick={onComplete} className="w-full h-12 text-base rounded-xl">
          {language === 'bn' ? 'পরবর্তী ধাপ →' : 'Next Step →'}
        </Button>
      </div>
    );
  }

  return (
    <div className="space-y-4">
      <div className="space-y-3">
        <div>
          <Label>{language === 'bn' ? 'শেডের নাম' : 'Shed Name'}</Label>
          <Input value={shedName} onChange={e => setShedName(e.target.value)} placeholder={language === 'bn' ? 'শেড ১' : 'Shed 1'} className="mt-1" />
        </div>
        <div>
          <Label>{language === 'bn' ? 'পাখির ধারণক্ষমতা' : 'Bird Capacity'}</Label>
          <Input type="number" value={capacity} onChange={e => setCapacity(e.target.value)} className="mt-1" />
        </div>
      </div>
      <Button onClick={handleAdd} disabled={!shedName.trim() || addShed.isPending} className="w-full h-12 text-base rounded-xl">
        {addShed.isPending ? <Loader2 className="h-5 w-5 animate-spin" /> : (language === 'bn' ? 'শেড যোগ করুন →' : 'Add Shed →')}
      </Button>
    </div>
  );
}

export function StepSetChickAge({ onComplete }: { onComplete: () => void }) {
  const { user, language } = useAuth();
  const { selectedFarmId } = useFarmContext();
  const [ageWeeks, setAgeWeeks] = useState('0');
  const [farmType, setFarmType] = useState<string>('layer');
  const [saving, setSaving] = useState(false);
  const { toast } = useToast();

  const handleSave = async () => {
    if (!user) return;
    if (!selectedFarmId) {
      toast({
        title: language === 'bn' ? 'খামার নির্বাচন করুন' : 'Select a farm first',
        variant: 'destructive',
      });
      return;
    }
    setSaving(true);
    // Scope updates to the selected farm — never all farms of this user.
    const [flockRes, shedRes] = await Promise.all([
      supabase
        .from('flock_info')
        .update({ age_weeks: parseInt(ageWeeks, 10) || 0 })
        .eq('farm_id', selectedFarmId)
        .select('id'),
      supabase
        .from('sheds')
        .update({ farm_type: farmType })
        .eq('farm_id', selectedFarmId),
    ]);
    setSaving(false);

    if (flockRes.error || shedRes.error) {
      toast({
        title: language === 'bn' ? 'সংরক্ষণ ব্যর্থ হয়েছে' : 'Save failed',
        description: (flockRes.error || shedRes.error)?.message,
        variant: 'destructive',
      });
      return;
    }
    if (!flockRes.data || flockRes.data.length === 0) {
      toast({
        title: language === 'bn' ? 'এই খামারের ফ্লক তথ্য পাওয়া যায়নি' : 'No flock record for this farm',
        variant: 'destructive',
      });
      return;
    }
    toast({ title: language === 'bn' ? '✅ বয়স ও খামারের ধরণ সেট হয়েছে' : '✅ Age & farm type saved' });
    onComplete();
  };


  return (
    <div className="space-y-4">
      <div className="space-y-3">
        <div>
          <Label>{language === 'bn' ? 'খামারের ধরণ' : 'Farm Type'}</Label>
          <Select value={farmType} onValueChange={setFarmType}>
            <SelectTrigger className="mt-1"><SelectValue /></SelectTrigger>
            <SelectContent>
              <SelectItem value="layer">🥚 {language === 'bn' ? 'লেয়ার' : 'Layer'}</SelectItem>
              <SelectItem value="broiler">🍗 {language === 'bn' ? 'ব্রয়লার' : 'Broiler'}</SelectItem>
            </SelectContent>
          </Select>
        </div>
        <div>
          <Label>{language === 'bn' ? 'বর্তমান বয়স (সপ্তাহ)' : 'Current Age (weeks)'}</Label>
          <Input type="number" value={ageWeeks} onChange={e => setAgeWeeks(e.target.value)} min="0" max="120" className="mt-1" />
          <p className="text-xs text-muted-foreground mt-1">
            {farmType === 'broiler'
              ? (language === 'bn' ? '০ = আজকে বাচ্চা এসেছে' : '0 = chicks arrived today')
              : (language === 'bn' ? 'লেয়ার মুরগির বর্তমান বয়স' : 'Current age of layer birds')
            }
          </p>
        </div>
      </div>
      <Button onClick={handleSave} disabled={saving} className="w-full h-12 text-base rounded-xl">
        {language === 'bn' ? '🐣 বয়স সেট করুন →' : '🐣 Set Age →'}
      </Button>
    </div>
  );
}

const PROFILE_PRESETS: Record<string, {
  profile_override: string;
  temperature_max: number;
  temperature_min: number;
  ammonia_max: number;
}> = {
  conservative: { profile_override: 'conservative', temperature_max: 32, temperature_min: 19, ammonia_max: 20 },
  balanced: { profile_override: 'balanced', temperature_max: 34, temperature_min: 18, ammonia_max: 25 },
  aggressive: { profile_override: 'aggressive', temperature_max: 35, temperature_min: 17, ammonia_max: 28 },
};

export function StepAutomationProfile({ onComplete }: { onComplete: () => void }) {
  const { user, language } = useAuth();
  const { selectedFarmId } = useFarmContext();
  const { toast } = useToast();
  const [profile, setProfile] = useState<string>('balanced');
  const [saving, setSaving] = useState(false);

  const handleSaveProfile = async () => {
    if (!user || !selectedFarmId) {
      toast({
        title: language === 'bn' ? 'খামার নির্বাচন করুন' : 'Select a farm first',
        variant: 'destructive',
      });
      return;
    }
    setSaving(true);
    const preset = PROFILE_PRESETS[profile] ?? PROFILE_PRESETS.balanced;
    const { error } = await supabase
      .from('farm_settings')
      .update(preset)
      .eq('farm_id', selectedFarmId);
    setSaving(false);
    if (error) {
      toast({
        title: language === 'bn' ? 'প্রোফাইল সংরক্ষণ ব্যর্থ হয়েছে' : 'Failed to save profile',
        description: error.message,
        variant: 'destructive',
      });
      return;
    }
    toast({ title: language === 'bn' ? '✅ অটোমেশন প্রোফাইল সংরক্ষিত হয়েছে' : '✅ Automation profile saved' });
    onComplete();
  };

  return (
    <div className="space-y-3">
      {SETUP_AUTOMATION_PROFILES.map(p => (
        <button
          type="button"
          key={p.id}
          onClick={() => setProfile(p.id)}
          className={`w-full flex items-start gap-3 rounded-xl border p-4 transition-colors text-left ${
            profile === p.id ? 'bg-primary/10 border-primary/30 ring-2 ring-primary/20' : 'bg-muted/30 border-border hover:bg-muted/50'
          }`}
        >
          <span className="text-2xl mt-0.5">{p.icon}</span>
          <div>
            <p className="font-semibold text-sm">{language === 'bn' ? p.bn : p.en}</p>
            <p className="text-xs text-muted-foreground">{language === 'bn' ? p.desc_bn : p.desc_en}</p>
          </div>
        </button>
      ))}
      <Button onClick={handleSaveProfile} disabled={saving} className="w-full h-12 text-base rounded-xl mt-2">
        {saving ? <Loader2 className="h-5 w-5 animate-spin" /> : (language === 'bn' ? '⚙️ প্রোফাইল সিলেক্ট →' : '⚙️ Select Profile →')}
      </Button>
    </div>
  );
}
