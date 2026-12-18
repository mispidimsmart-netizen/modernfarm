import { useContext, useEffect, useState } from 'react';
import { supabase } from '@/integrations/supabase/client';
import { FarmContext } from '@/context/FarmContext';
import { ShedContext } from '@/hooks/useSheds';
import type { FarmOption } from './types';

/**
 * Loads farms (admin selector) and auto-fills credentials (farm/shed/device token)
 * for the current user's active farm/shed or the admin-selected farm.
 */
export function useFirmwareCredentials(showFarmSelector: boolean) {
  const ctxFarmId = useContext(FarmContext)?.selectedFarmId ?? null;
  const shedCtx = useContext(ShedContext);
  const ctxShedId = shedCtx?.selectedShedId ?? null;

  const [allFarms, setAllFarms] = useState<FarmOption[]>([]);
  const [selectedFarmId, setSelectedFarmId] = useState('');
  const [farmId, setFarmId] = useState('');
  const [shedId, setShedId] = useState('');
  const [shedName, setShedName] = useState('');
  const [deviceToken, setDeviceToken] = useState('');
  const [deviceSecret, setDeviceSecret] = useState('');
  const [autoLoaded, setAutoLoaded] = useState(false);

  // Admin: list of farms to pick from
  useEffect(() => {
    if (!showFarmSelector) return;
    const fetchAllFarms = async () => {
      try {
        const { data: farms } = await supabase
          .from('farms')
          .select('id, name, name_en, owner_id')
          .eq('is_active', true)
          .order('name');
        if (!farms?.length) return;

        const ownerIds = [...new Set(farms.map((f) => f.owner_id))];
        const { data: profiles } = await supabase
          .from('profiles')
          .select('id, phone, farm_name')
          .in('id', ownerIds);

        const profileIds = new Set(profiles?.map((p) => p.id) || []);
        const phoneMap = new Map(profiles?.map((p) => [p.id, p.phone]) || []);
        const farmNameMap = new Map(profiles?.map((p) => [p.id, p.farm_name]) || []);
        // Only farms whose owner still has a valid profile
        setAllFarms(
          farms
            .filter((f) => profileIds.has(f.owner_id))
            .map((f) => ({
              ...f,
              name: farmNameMap.get(f.owner_id) || f.name,
              owner_phone: phoneMap.get(f.owner_id) || '',
            })),
        );
      } catch (err) {
        console.warn('Could not fetch farms:', err);
      }
    };
    fetchAllFarms();
  }, [showFarmSelector]);

  // Auto-load credentials for the resolved farm & shed
  useEffect(() => {
    const fetchCredentials = async (targetFarmId?: string, targetShedId?: string | null) => {
      try {
        const { data: { user } } = await supabase.auth.getUser();
        if (!user) return;

        let farm: { id: string; name: string } | null = null;

        if (targetFarmId) {
          const { data } = await supabase.from('farms').select('id, name').eq('id', targetFarmId).limit(1);
          farm = data?.[0] || null;
        } else if (!showFarmSelector) {
          const { data } = await supabase
            .from('farms')
            .select('id, name')
            .eq('owner_id', user.id)
            .eq('is_active', true)
            .limit(1);
          farm = data?.[0] || null;
        }
        if (!farm) return;

        setFarmId(farm.id);

        let shed: { id: string; name: string } | null = null;
        if (targetShedId) {
          const { data: matchedSheds } = await supabase
            .from('sheds')
            .select('id, name')
            .eq('farm_id', farm.id)
            .eq('id', targetShedId)
            .limit(1);
          shed = matchedSheds?.[0] || null;
        }
        if (!shed) {
          const { data: fallbackSheds } = await supabase
            .from('sheds')
            .select('id, name')
            .eq('farm_id', farm.id)
            .limit(1);
          shed = fallbackSheds?.[0] || null;
        }
        const resolvedShedId = shed?.id || '';
        setShedId(resolvedShedId);
        setShedName(shed?.name || '');

        let deviceId: string | undefined;
        if (resolvedShedId) {
          const { data: shedDevices } = await supabase
            .from('device_tokens')
            .select('id')
            .eq('farm_id', farm.id)
            .eq('shed_id', resolvedShedId)
            .eq('is_active', true)
            .limit(1);
          deviceId = shedDevices?.[0]?.id;
        }
        if (!deviceId && !targetShedId) {
          const { data: farmDevices } = await supabase
            .from('device_tokens')
            .select('id')
            .eq('farm_id', farm.id)
            .eq('is_active', true)
            .limit(1);
          deviceId = farmDevices?.[0]?.id;
        }
        if (deviceId) {
          const { data: credential, error: credentialError } = await supabase.rpc(
            'get_device_provisioning_token',
            { _device_token_id: deviceId },
          );
          if (credentialError) throw credentialError;
          setDeviceToken((credential as { token?: string } | null)?.token || '');

          // Provision (or reuse) the HMAC secret so the generated firmware signs
          // every cloud request. The device promotes itself to signed mode on
          // its first valid signature — no downtime for boards still unsigned.
          const { data: secret, error: secretError } = await supabase.rpc(
            'provision_device_secret',
            { _device_token_id: deviceId },
          );
          if (secretError) {
            console.warn('Could not provision device secret:', secretError);
            setDeviceSecret('');
          } else {
            setDeviceSecret((secret as string | null) || '');
          }
        } else {
          setDeviceToken('');
          setDeviceSecret('');
        }

        setAutoLoaded(true);
      } catch (err) {
        console.warn('Could not auto-load credentials:', err);
      }
    };

    if (showFarmSelector && selectedFarmId) fetchCredentials(selectedFarmId, null);
    else if (!showFarmSelector) fetchCredentials(ctxFarmId || undefined, ctxShedId);
  }, [showFarmSelector, selectedFarmId, ctxFarmId, ctxShedId]);

  const selectFarm = (id: string) => {
    setSelectedFarmId(id);
    setAutoLoaded(false);
    setDeviceToken('');
    setDeviceSecret('');
    setShedId('');
    setShedName('');
    setFarmId('');
  };

  return {
    allFarms,
    selectedFarmId,
    selectFarm,
    farmId,
    shedId,
    setShedId,
    shedName,
    setShedName,
    deviceToken,
    setDeviceToken,
    deviceSecret,
    autoLoaded,
  };
}
