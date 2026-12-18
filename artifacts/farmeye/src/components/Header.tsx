import { useState, useMemo, useContext } from 'react';
import { Wifi, WifiOff, LogOut, Globe, ArrowLeft, Building2, Crown, Shield, ChevronDown, Check, Search } from 'lucide-react';
import farmeyeLogo from '@/assets/farmeye-logo-new-gen.png';
import { useLocation, useNavigate } from 'react-router-dom';
import { useAuth } from '@/context/AuthContext';
import { useProfile, useDeviceStatus } from '@/hooks/useFarmData';
import { useAllDeviceHealth } from '@/hooks/useDeviceHealth';
import { useRealtimeDeviceStatus } from '@/hooks/useRealtimeSensorData';
import { ShedContext } from '@/hooks/useSheds';
import { isDeviceOnline as isDeviceOnlineFresh } from '@/lib/deviceFreshness';
import { useUserRole } from '@/hooks/useUserRole';
import { usePlatformRole } from '@/hooks/usePlatformRole';
import { useFarmContext } from '@/context/FarmContext';
import { translations } from '@/lib/translations';
import { cn } from '@/lib/utils';
import { Button } from '@/components/ui/button';
import { Badge } from '@/components/ui/badge';
import {
  DropdownMenu,
  DropdownMenuContent,
  DropdownMenuItem,
  DropdownMenuLabel,
  DropdownMenuSeparator,
  DropdownMenuTrigger,
} from '@/components/ui/dropdown-menu';
import { ThemeToggle } from '@/components/ThemeToggle';
import { AlertBell } from '@/components/AlertBell';

export function Header() {
  const { language, setLanguage, user, signOut } = useAuth();
  const { data: profile } = useProfile();
  const selectedShedId = useContext(ShedContext)?.selectedShedId ?? null;
  const { data: deviceStatus } = useDeviceStatus(selectedShedId);
  const { data: deviceHealth } = useAllDeviceHealth();
  const { isDeviceOnline: realtimeDeviceOnline } = useRealtimeDeviceStatus();
  const { data: userRole } = useUserRole();
  const { data: platformRole } = usePlatformRole();
  const primaryOrg = platformRole?.orgs?.[0];
  const orgClickable = !!primaryOrg && (primaryOrg.my_role === 'org_owner' || primaryOrg.my_role === 'org_admin');
  const { farms, currentFarm, setSelectedFarmId, selectedFarmId } = useFarmContext();
  const location = useLocation();
  const navigate = useNavigate();
  // S1.4 — search input only when farmer manages many farms (≥6).
  const [farmSearch, setFarmSearch] = useState('');
  const showFarmSearch = farms.length > 5;
  const filteredFarms = useMemo(() => {
    if (!farmSearch.trim()) return farms;
    const q = farmSearch.toLowerCase().trim();
    return farms.filter(f =>
      f.name?.toLowerCase().includes(q) || f.name_en?.toLowerCase().includes(q)
    );
  }, [farms, farmSearch]);

  // Single source of truth for "online": the shared freshness helper, evaluated
  // against BOTH heartbeat rows (device_health) and the live ack stream
  // (device_status). Previously the badge read only device_health while the
  // reconnect toast read device_status, so the two could contradict each other.
  const healthOnline = (deviceHealth || [])
    .filter((d: any) => !selectedFarmId || !d.farm_id || d.farm_id === selectedFarmId)
    .filter((d: any) => !selectedShedId || !d.shed_id || d.shed_id === selectedShedId)
    .some((d: any) => isDeviceOnlineFresh(d));
  const isConnected = healthOnline || realtimeDeviceOnline;
  const isHomePage = location.pathname === '/' || location.pathname === '/dashboard';
  const farmDisplayName =
    (currentFarm && (language === 'bn' ? currentFarm.name : currentFarm.name_en)) ||
    profile?.farm_name ||
    (language === 'bn' ? 'আমার খামার' : 'My Farm');
  const hasMultipleFarms = farms.length > 1;

  const handleBack = () => {
    // Always navigate to home page for consistent behavior
    navigate('/');
  };

  return (
    <header className="sticky top-7 z-40 border-b bg-card/95 px-4 py-3 backdrop-blur-md pt-safe">
      <div className="flex items-center justify-between gap-2">
        <div className="flex min-w-0 flex-1 items-center gap-2">

          {/* Back button - show on non-home pages */}
          {!isHomePage && (
            <Button
              variant="ghost"
              size="icon"
              onClick={handleBack}
              aria-label={language === 'bn' ? 'হোমে ফিরে যান' : 'Back to home'}
              className="h-9 w-9 shrink-0"
            >
              <ArrowLeft size={20} />
            </Button>
          )}
          
          {/* FarmEye Logo & Name */}
          <div className="flex h-9 w-9 sm:h-11 sm:w-11 items-center justify-center rounded-xl shrink-0 overflow-hidden border-2 border-border bg-white">
            <img src={farmeyeLogo} alt="FarmEye" decoding="async" className="h-7 w-7 sm:h-9 sm:w-9 object-contain" />
          </div>
          <span className="hidden sm:inline font-bold text-foreground text-base">FarmEye</span>
          
          {/* Divider */}
          <div className="hidden sm:block h-5 w-px bg-border mx-1" />

          
          {/* Farm Name & Status */}
          <div className="min-w-0 flex-1">
            {hasMultipleFarms ? (
              <DropdownMenu>
                <DropdownMenuTrigger asChild>
                  <button
                    type="button"
                    className="group flex items-center gap-1 rounded-md px-1 -mx-1 hover:bg-accent transition-colors max-w-full"
                    aria-label={language === 'bn' ? 'খামার পরিবর্তন' : 'Switch farm'}
                  >
                    <h1 className="text-sm font-medium text-foreground truncate">
                      {farmDisplayName}
                    </h1>
                    <ChevronDown size={14} className="text-muted-foreground flex-shrink-0 group-hover:text-foreground transition-colors" />
                  </button>
                </DropdownMenuTrigger>
                <DropdownMenuContent align="start" className="w-64 max-h-[60vh] overflow-y-auto">
                  <DropdownMenuLabel className="text-xs">
                    {language === 'bn' ? 'খামার নির্বাচন' : 'Switch farm'}
                  </DropdownMenuLabel>
                  <DropdownMenuSeparator />
                  {showFarmSearch && (
                    <div className="sticky top-0 z-10 bg-popover px-2 pb-2">
                      <div className="relative">
                        <Search size={12} className="absolute left-2 top-1/2 -translate-y-1/2 text-muted-foreground" />
                        <input
                          type="search"
                          value={farmSearch}
                          onChange={e => setFarmSearch(e.target.value)}
                          onKeyDown={e => e.stopPropagation()}
                          placeholder={language === 'bn' ? 'খামার খুঁজুন...' : 'Search farms...'}
                          aria-label={language === 'bn' ? 'খামার খুঁজুন' : 'Search farms'}
                          className="w-full rounded-md border border-input bg-background pl-7 pr-2 py-1.5 text-xs focus-visible:outline-none focus-visible:ring-2 focus-visible:ring-primary"
                        />
                      </div>
                    </div>
                  )}
                  {filteredFarms.length === 0 ? (
                    <div className="px-3 py-4 text-center text-xs text-muted-foreground">
                      {language === 'bn' ? 'কোনো খামার পাওয়া যায়নি' : 'No farms found'}
                    </div>
                  ) : (
                    filteredFarms.map(f => (
                      <DropdownMenuItem
                        key={f.id}
                        onSelect={() => { setSelectedFarmId(f.id); setFarmSearch(''); }}
                        className="flex items-center justify-between gap-2"
                      >
                        <span className="truncate">
                          {language === 'bn' ? f.name : f.name_en}
                        </span>
                        {f.id === selectedFarmId && (
                          <Check size={14} className="text-primary flex-shrink-0" />
                        )}
                      </DropdownMenuItem>
                    ))
                  )}
                </DropdownMenuContent>
              </DropdownMenu>
            ) : (
              <h1 className="text-sm font-medium text-foreground truncate">
                {farmDisplayName}
              </h1>
            )}
            <div className="flex items-center gap-2 flex-wrap">
              {primaryOrg && (
                <button
                  type="button"
                  onClick={() => orgClickable && navigate('/org-admin')}
                  disabled={!orgClickable}
                  className={cn(
                    'flex items-center gap-1 rounded-full border px-1.5 py-0 text-[10px] font-medium leading-none h-[18px] transition-colors',
                    'border-primary/30 bg-primary/10 text-primary',
                    orgClickable && 'hover:bg-primary/20 cursor-pointer',
                    !orgClickable && 'cursor-default opacity-90'
                  )}
                  title={primaryOrg.name}
                >
                  {primaryOrg.my_role === 'org_owner' ? (
                    <Crown size={10} />
                  ) : primaryOrg.my_role === 'org_admin' ? (
                    <Shield size={10} />
                  ) : (
                    <Building2 size={10} />
                  )}
                  <span className="max-w-[110px] truncate">{primaryOrg.name}</span>
                </button>
              )}
              {userRole?.role === 'worker' && (
                <Badge variant="secondary" className="text-[10px] px-1.5 py-0">
                  {language === 'bn' ? 'কর্মী' : 'Worker'}
                </Badge>
              )}
              {isConnected ? (
                <span className="flex items-center gap-1 text-[10px] text-status-normal">
                  <Wifi size={10} />
                  {translations.status.connected[language]}
                </span>
              ) : (
                <span className="flex items-center gap-1 text-[10px] text-status-danger">
                  <WifiOff size={10} />
                  {translations.status.disconnected[language]}
                </span>
              )}
            </div>
          </div>
        </div>

        <div className="flex shrink-0 items-center gap-0.5 sm:gap-1">
          <AlertBell />
          <ThemeToggle />
          
          <Button
            variant="ghost"
            size="sm"
            onClick={() => setLanguage(language === 'bn' ? 'en' : 'bn')}
            className="flex items-center gap-1 px-2 text-xs"
          >
            <Globe size={14} />
            {language === 'bn' ? 'EN' : 'বাং'}
          </Button>
          
          {user && (
            <Button
              variant="ghost"
              size="icon"
              onClick={signOut}
              aria-label={language === 'bn' ? 'লগআউট' : 'Log out'}
              title={language === 'bn' ? 'লগআউট' : 'Log out'}
              className="h-9 w-9 shrink-0 text-muted-foreground"
            >
              <LogOut size={18} />
            </Button>
          )}
        </div>

      </div>
    </header>
  );
}
