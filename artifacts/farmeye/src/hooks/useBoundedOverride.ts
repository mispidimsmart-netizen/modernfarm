/**
 * Bounded Override — DISPLAY ONLY
 * 
 * Override time limits and bio-range enforcement run on
 * ESP32 firmware and backend safety-engine.
 * This hook reads safety_status and provides display + command interface.
 * 
 * startOverride/endOverride still write to device_status (user intent),
 * but the ENFORCEMENT (auto-revert, bio limits) is firmware-side.
 */

import { useCallback } from 'react';
import { supabase } from '@/integrations/supabase/client';
import { useAuth } from '@/context/AuthContext';
import { useSafetyStatus } from './useSafetyStatus';
import { useSelectedShed } from './useSheds';
import { useFarmContext } from '@/context/FarmContext';
import { toast } from 'sonner';

const BIO_TEMP_MIN = 26;
const BIO_TEMP_MAX = 35;

export interface OverrideRequest {
  reason: string;
  targetTemp?: number;
}

export interface BoundedOverrideState {
  isOverrideActive: boolean;
  overrideStartTime: number | null;
  overrideReason: string | null;
  isOutOfBioRange: boolean;
  remainingSeconds: number | null;
}

export function useBoundedOverride() {
  const { user, language } = useAuth();
  const safety = useSafetyStatus();
  const { selectedShedId } = useSelectedShed();
  const { selectedFarmId } = useFarmContext();

  const isWithinBioLimits = useCallback((temp: number) => {
    return temp >= BIO_TEMP_MIN && temp <= BIO_TEMP_MAX;
  }, []);

  // Send override request to device_status — firmware enforces limits
  const startOverride = useCallback(async (request: OverrideRequest, _isOutOfRange: boolean) => {
    if (!user) return;
    // Hard-fail without a farm: a user_id-only override write would hit every
    // farm/shed this account owns.
    if (!selectedFarmId) {
      console.error('[useBoundedOverride] NO_FARM_SELECTED — override write skipped');
      return;
    }

    try {
      // Update device_status scoped to BOTH farm and shed when known so a
      // single-shed override does not leak across the user's other sheds.
      let upd = supabase
        .from('device_status')
        .update({
          desired_manual_override: true,
          updated_at: new Date().toISOString(),
        })
        .eq('farm_id', selectedFarmId);
      if (selectedShedId) upd = upd.eq('shed_id', selectedShedId);
      const { error: startErr } = await upd;
      if (startErr) throw startErr;

      // Log override intent
      await (supabase.from('farm_audit_logs') as any).insert({
        user_id: user.id,
        farm_id: selectedFarmId,
        shed_id: selectedShedId ?? null,
        action_type: 'override_requested',
        action_category: 'safety_override',
        severity: _isOutOfRange ? 'critical' : 'warning',
        source: 'app',
        metadata: {
          override_reason: request.reason,
          target_temp: request.targetTemp,
          is_out_of_range: _isOutOfRange,
        },
      });

      toast.info(
        language === 'bn' ? '⏱️ ম্যানুয়াল ওভাররাইড সক্রিয়' : '⏱️ Manual override activated',
        { description: language === 'bn' ? 'ফার্মওয়্যার সময়সীমা প্রয়োগ করবে' : 'Firmware will enforce time limits' }
      );
    } catch (err) {
      console.error('Failed to start override:', err);
    }
  }, [user, selectedFarmId, selectedShedId, language]);

  // Send end-override request — same farm+shed scoping as startOverride
  const endOverride = useCallback(async () => {
    if (!user) return;
    if (!selectedFarmId) {
      console.error('[useBoundedOverride] NO_FARM_SELECTED — end-override skipped');
      return;
    }

    try {
      let upd = supabase
        .from('device_status')
        .update({
          desired_manual_override: false,
          updated_at: new Date().toISOString(),
        })
        .eq('farm_id', selectedFarmId);
      if (selectedShedId) upd = upd.eq('shed_id', selectedShedId);
      const { error: endErr } = await upd;
      if (endErr) throw endErr;

      toast.success(
        language === 'bn' ? '✅ অটো মোডে ফিরে এসেছে' : '✅ Returned to AUTO mode'
      );
    } catch (err) {
      console.error('Failed to end override:', err);
    }
  }, [user, selectedFarmId, selectedShedId, language]);

  // Read state from safety_status (display-only)
  const state: BoundedOverrideState = {
    isOverrideActive: safety.overrideActive,
    overrideStartTime: null,
    overrideReason: safety.status.override_reason,
    isOutOfBioRange: safety.status.override_out_of_bio_range,
    remainingSeconds: safety.overrideRemainingSeconds,
  };

  return {
    ...state,
    startOverride,
    endOverride,
    isWithinBioLimits,
    BIO_TEMP_MIN,
    BIO_TEMP_MAX,
  };
}
