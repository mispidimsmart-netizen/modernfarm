DROP POLICY IF EXISTS "roadmap_read_all_auth" ON public.phase_c_roadmap;
CREATE POLICY "roadmap_super_admin_read" ON public.phase_c_roadmap
  FOR SELECT TO authenticated
  USING (public.is_super_admin(auth.uid()));