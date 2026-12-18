import { useEffect, useState, useContext } from 'react';
import { useMutation, useQuery, useQueryClient } from '@tanstack/react-query';
import { supabase } from '@/integrations/supabase/client';
import { useAuth } from '@/context/AuthContext';
import { useFarmContext } from '@/context/FarmContext';
import { ShedContext } from '@/hooks/useSheds';
import { useToast } from '@/hooks/use-toast';

/**
 * Data layer for the Device & System settings tab.
 * Owns every Supabase read/write so the section components stay presentational.
 * All queries are farm-scoped — never drop the `farm_id` filter.
 */
export function useDeviceSystemData() {
  const { language, user } = useAuth();
  const { selectedFarmId } = useFarmContext();
  const selectedShedId = useContext(ShedContext)?.selectedShedId ?? null;
  const { toast } = useToast();
  const queryClient = useQueryClient();

  const [showEventLogs, setShowEventLogs] = useState(false);
  const [showErrorLogs, setShowErrorLogs] = useState(false);

  // ---- Calibration (farm-scoped) -----------------------------------------
  const [tempOffset, setTempOffset] = useState(0);
  const [humidityOffset, setHumidityOffset] = useState(0);
  const [ammoniaOffset, setAmmoniaOffset] = useState(0);

  const { data: calibration } = useQuery({
    queryKey: ['device_calibration', selectedFarmId],
    queryFn: async () => {
      if (!selectedFarmId) return null;
      const { data, error } = await supabase
        .from('device_calibration')
        .select('*')
        .eq('farm_id', selectedFarmId)
        .order('updated_at', { ascending: false })
        .limit(1)
        .maybeSingle();
      if (error) throw error;
      return data;
    },
    enabled: !!selectedFarmId,
  });

  useEffect(() => {
    if (!calibration) {
      setTempOffset(0);
      setHumidityOffset(0);
      setAmmoniaOffset(0);
      return;
    }
    const c: any = calibration;
    setTempOffset(
      c.temperature_offset_celsius !== undefined && c.temperature_offset_celsius !== null
        ? Number(c.temperature_offset_celsius)
        : 0
    );
    setHumidityOffset(
      c.humidity_offset_percent !== undefined && c.humidity_offset_percent !== null
        ? Number(c.humidity_offset_percent)
        : 0
    );
    setAmmoniaOffset(
      c.ammonia_offset_ppm !== undefined && c.ammonia_offset_ppm !== null
        ? Number(c.ammonia_offset_ppm)
        : 0
    );
  }, [calibration, selectedFarmId]);

  const saveCalibration = useMutation({
    mutationFn: async () => {
      if (!user || !selectedFarmId) throw new Error('No farm selected');
      const existingId = (calibration as any)?.id as string | undefined;
      const basePayload = {
        temperature_offset_celsius: tempOffset,
        humidity_offset_percent: humidityOffset,
        ammonia_offset_ppm: ammoniaOffset,
        updated_at: new Date().toISOString(),
      };
      if (existingId) {
        // Update in place — avoids duplicate rows on rapid clicks
        const { error } = await supabase
          .from('device_calibration')
          .update(basePayload)
          .eq('id', existingId)
          .eq('farm_id', selectedFarmId);
        if (error) throw error;
      } else {
        const { error } = await supabase
          .from('device_calibration')
          .insert({ user_id: user.id, farm_id: selectedFarmId, ...basePayload });
        if (error) throw error;
      }
    },
    onSuccess: () => {
      queryClient.invalidateQueries({ queryKey: ['device_calibration'] });
      toast({
        title: language === 'bn' ? 'ক্যালিব্রেশন সেভ হয়েছে' : 'Calibration saved',
        description:
          language === 'bn'
            ? 'অফসেট DB-তে সংরক্ষিত — ESP32 পরবর্তী সিঙ্কে গ্রহণ করবে'
            : 'Offsets saved to DB — ESP32 will fetch on next sync',
      });
    },
    onError: (err: any) => {
      toast({
        title: language === 'bn' ? 'সেভ ব্যর্থ' : 'Save failed',
        description: err.message,
        variant: 'destructive',
      });
    },
  });

  const persistCalibration = () => {
    saveCalibration.mutate();
  };

  // ---- Device tokens -----------------------------------------------------
  const { data: deviceTokens } = useQuery({
    queryKey: ['device_tokens', selectedFarmId],
    queryFn: async () => {
      if (!selectedFarmId) return [];
      const { data, error } = await supabase
        .from('device_tokens')
        .select('id, user_id, device_name, farm_id, shed_id, is_active, last_seen_at, created_at, secret_version, secret_rotated_at, mqtt_enabled, mesh_role, mesh_group_id')
        .eq('farm_id', selectedFarmId)
        .order('created_at', { ascending: false });
      if (error) throw error;
      return data;
    },
    enabled: !!selectedFarmId,
  });

  const addDeviceToken = useMutation({
    mutationFn: async ({ name, shedId }: { name: string; shedId?: string }) => {
      if (!user) throw new Error('Not authenticated');
      if (!selectedFarmId) throw new Error('No farm selected');
      const { data, error } = await supabase.rpc('create_legacy_device_token', {
        _farm_id: selectedFarmId,
        _device_name: name,
        _shed_id: shedId || undefined,
      });
      if (error) throw error;
      return (data as { token: string }).token;
    },
    onSuccess: async (token) => {
      queryClient.invalidateQueries({ queryKey: ['device_tokens'] });
      let copied = false;
      try {
        await navigator.clipboard.writeText(token);
        copied = true;
      } catch {
        copied = false;
      }
      toast({
        title: language === 'bn' ? 'ডিভাইস যোগ হয়েছে' : 'Device Added',
        description: copied
          ? (language === 'bn' ? 'নতুন টোকেন clipboard-এ কপি হয়েছে' : 'The new token was copied to the clipboard')
          : (language === 'bn' ? 'ডিভাইস যোগ হয়েছে — কপি বাটনে টোকেন কপি করুন' : 'Device added — use Copy button to copy token'),
      });
    },
  });

  const deleteDeviceToken = useMutation({
    mutationFn: async (id: string) => {
      if (!selectedFarmId) throw new Error('No farm selected');
      const { error } = await supabase
        .from('device_tokens')
        .delete()
        .eq('id', id)
        .eq('farm_id', selectedFarmId);
      if (error) throw error;
    },
    onSuccess: () => {
      queryClient.invalidateQueries({ queryKey: ['device_tokens'] });
    },
  });

  // ---- Logs --------------------------------------------------------------
  const { data: eventLogs, refetch: refetchEventLogs } = useQuery({
    queryKey: ['event_logs', selectedFarmId],
    queryFn: async () => {
      if (!selectedFarmId) return [];
      const { data, error } = await supabase
        .from('alerts')
        .select('*')
        .eq('farm_id', selectedFarmId)
        .order('created_at', { ascending: false })
        .limit(50);
      if (error) throw error;
      return data;
    },
    enabled: !!selectedFarmId && showEventLogs,
  });

  const { data: errorLogs, refetch: refetchErrorLogs } = useQuery({
    queryKey: ['error_logs', selectedFarmId],
    queryFn: async () => {
      if (!selectedFarmId) return [];
      const { data, error } = await supabase
        .from('alerts')
        .select('*')
        .eq('farm_id', selectedFarmId)
        .eq('severity', 'danger')
        .order('created_at', { ascending: false })
        .limit(50);
      if (error) throw error;
      return data;
    },
    enabled: !!selectedFarmId && showErrorLogs,
  });

  // ---- Device commands ---------------------------------------------------
  const sendDeviceCommand = async (commandType: 'restart') => {
    if (!user || !selectedFarmId) {
      toast({
        title: language === 'bn' ? 'ত্রুটি' : 'Error',
        description: language === 'bn' ? 'ফার্ম নির্বাচিত নয়' : 'No farm selected',
        variant: 'destructive',
      });
      return false;
    }
    const targetToken = selectedShedId
      ? (deviceTokens ?? []).find((t) => t.is_active && t.shed_id === selectedShedId)
      : (deviceTokens ?? []).find((t) => t.is_active);
    if (selectedShedId && !targetToken) {
      toast({
        title: language === 'bn' ? 'ডিভাইস নেই' : 'No device in shed',
        description:
          language === 'bn'
            ? 'নির্বাচিত শেডের কোনো সক্রিয় কন্ট্রোলার টোকেন পাওয়া যায়নি'
            : 'No active controller token found for the selected shed',
        variant: 'destructive',
      });
      return false;
    }
    const { error } = await supabase.from('device_commands').insert({
      user_id: user.id,
      farm_id: selectedFarmId,
      shed_id: targetToken?.shed_id ?? selectedShedId ?? null,
      device_name: targetToken?.device_name || 'ESP32',
      command_type: commandType,
      command_value: true,
      executed: false,
    });
    if (error) {
      toast({
        title: language === 'bn' ? 'ত্রুটি' : 'Error',
        description: error.message,
        variant: 'destructive',
      });
      return false;
    }
    return true;
  };

  const restartDevice = async () => {
    if (!(await sendDeviceCommand('restart'))) return;
    toast({
      title: language === 'bn' ? 'রিস্টার্ট কমান্ড পাঠানো হয়েছে' : 'Restart command sent',
      description:
        language === 'bn' ? 'ডিভাইস পরবর্তী চেকইনে রিস্টার্ট হবে' : 'Device will restart at next check-in',
    });
  };

  const factoryReset = async () => {
    toast({
      title: language === 'bn' ? 'রিমোট ফ্যাক্টরি রিসেট সমর্থিত নয়' : 'Remote factory reset not supported',
      description:
        language === 'bn'
          ? 'নিরাপত্তার জন্য V8 কন্ট্রোলারে ফ্যাক্টরি রিসেট করতে ডিভাইসের RESET বাটন ব্যবহার করুন বা নতুন WiFi পাঠান'
          : 'For hardware safety, V8 firmware disables remote wipe — use the physical RESET button or Set WiFi',
      variant: 'destructive',
    });
  };

  const copyToClipboard = async (text: string) => {
    try {
      await navigator.clipboard.writeText(text);
      toast({ title: language === 'bn' ? 'কপি হয়েছে!' : 'Copied!' });
    } catch (err) {
      console.error('Copy failed:', err);
    }
  };

  const copyDeviceToken = async (deviceTokenId: string) => {
    const { data, error } = await supabase.rpc('get_device_provisioning_token', {
      _device_token_id: deviceTokenId,
    });
    if (error) {
      toast({
        title: language === 'bn' ? 'টোকেন পাওয়া যায়নি' : 'Could not retrieve token',
        description: error.message,
        variant: 'destructive',
      });
      return;
    }
    const token = (data as { token?: string } | null)?.token;
    if (token) await copyToClipboard(token);
  };

  return {
    // calibration
    tempOffset,
    setTempOffset,
    humidityOffset,
    setHumidityOffset,
    ammoniaOffset,
    setAmmoniaOffset,
    persistCalibration,
    savingCalibration: saveCalibration.isPending,
    // devices
    deviceTokens,
    addDeviceToken,
    deleteDeviceToken,
    copyToClipboard,
    copyDeviceToken,
    restartDevice,
    factoryReset,
    // logs
    showEventLogs,
    setShowEventLogs,
    showErrorLogs,
    setShowErrorLogs,
    eventLogs,
    refetchEventLogs,
    errorLogs,
    refetchErrorLogs,
  };
}
