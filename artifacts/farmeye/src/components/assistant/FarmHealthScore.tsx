import { memo, useMemo } from 'react';
import { motion } from 'framer-motion';
import { Activity, TrendingUp, TrendingDown, Minus, Sparkles, AlertTriangle } from 'lucide-react';
import { useAuth } from '@/context/AuthContext';
import { useRealtimeSensorData, useRealtimeDeviceStatus } from '@/hooks/useRealtimeSensorData';
import { useFarmSettings } from '@/hooks/useFarmData';
import { useWeatherCache } from '@/hooks/useWeather';
import { useSensorValidation } from '@/hooks/useSensorValidation';
import { useFarmHealthScore } from '@/hooks/useFarmHealthScore';
import { Card, CardContent } from '@/components/ui/card';

interface ScoreBreakdown {
  temperature: number;
  humidity: number;
  ammonia: number;
  sensors: number;
  devices: number;
}

function FarmHealthScoreImpl() {
  const { language } = useAuth();
  const { score, breakdown, trend, label } = useFarmHealthScore();

  // Gradient based on score
  const getGradient = () => {
    if (score >= 80) return 'from-emerald-500 via-green-500 to-teal-500';
    if (score >= 60) return 'from-amber-500 via-yellow-500 to-orange-500';
    if (score >= 40) return 'from-orange-500 via-red-400 to-rose-500';
    return 'from-red-600 via-rose-600 to-pink-600';
  };

  const TrendIcon = trend === 'up' ? TrendingUp : trend === 'down' ? TrendingDown : Minus;

  return (
    <Card className="overflow-hidden border-0 shadow-xl">
      <CardContent className="p-0">
        <div className={`relative bg-gradient-to-br ${getGradient()} p-5`}>
          {/* Decorative elements */}
          <div className="absolute inset-0 pointer-events-none overflow-hidden">
            <div className="absolute -right-10 -top-10 h-32 w-32 rounded-full bg-white/10 blur-2xl" />
            <div className="absolute -left-8 -bottom-8 h-24 w-24 rounded-full bg-black/10 blur-xl" />
          </div>

          <div className="relative z-10 flex items-center gap-4">
            {/* Score Circle */}
            <motion.div
              initial={{ scale: 0.8, opacity: 0 }}
              animate={{ scale: 1, opacity: 1 }}
              className="relative"
            >
              <div className="relative flex h-24 w-24 items-center justify-center rounded-full bg-white/20 backdrop-blur-sm border-4 border-white/30 shadow-xl">
                <div className="text-center">
                  <motion.span
                    key={score}
                    initial={{ scale: 1.2 }}
                    animate={{ scale: 1 }}
                    className="text-4xl font-black text-white drop-shadow-lg"
                  >
                    {score}
                  </motion.span>
                  <span className="text-xs text-white/80 block -mt-1">/100</span>
                </div>
              </div>
              {/* Pulse ring */}
              <div className="absolute inset-0 rounded-full animate-ping bg-white/20 opacity-50" style={{ animationDuration: '2s' }} />
            </motion.div>

            {/* Score Info */}
            <div className="flex-1">
              <div className="flex items-center gap-2 mb-1">
                <Activity className="h-4 w-4 text-white/80" />
                <span className="text-xs text-white/70 font-medium uppercase tracking-wider">
                  {language === 'bn' ? 'ফার্ম স্কোর' : 'Farm Score'}
                </span>
              </div>
              
              <p className="text-xl font-bold text-white mb-2">
                {label[language]}
              </p>

              {/* Trend indicator */}
              <div className="flex items-center gap-1.5 text-white/90">
                <TrendIcon className="h-4 w-4" />
                <span className="text-xs font-medium">
                  {trend === 'up' 
                    ? (language === 'bn' ? 'উন্নতি হচ্ছে' : 'Improving')
                    : trend === 'down'
                    ? (language === 'bn' ? 'নিচে নামছে' : 'Declining')
                    : (language === 'bn' ? 'স্থিতিশীল' : 'Stable')
                  }
                </span>
              </div>
            </div>
          </div>

          {/* Breakdown bars */}
          <div className="relative z-10 mt-4 grid grid-cols-5 gap-2">
            {[
              { key: 'temperature', icon: '🌡️', value: breakdown.temperature },
              { key: 'humidity', icon: '💧', value: breakdown.humidity },
              { key: 'ammonia', icon: '💨', value: breakdown.ammonia },
              { key: 'sensors', icon: '📡', value: breakdown.sensors },
              { key: 'devices', icon: '⚡', value: breakdown.devices },
            ].map(({ key, icon, value }) => (
              <div key={key} className="text-center">
                <span className="text-lg">{icon}</span>
                <div className="h-1.5 rounded-full bg-white/20 mt-1 overflow-hidden">
                  <motion.div
                    initial={{ width: 0 }}
                    animate={{ width: `${value}%` }}
                    transition={{ duration: 0.8, delay: 0.2 }}
                    className="h-full rounded-full bg-white"
                  />
                </div>
              </div>
            ))}
          </div>
        </div>
      </CardContent>
    </Card>
  );
}


export const FarmHealthScore = memo(FarmHealthScoreImpl);
