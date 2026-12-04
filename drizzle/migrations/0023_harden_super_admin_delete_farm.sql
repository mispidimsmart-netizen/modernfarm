REVOKE EXECUTE ON FUNCTION public.super_admin_delete_farm(uuid) FROM PUBLIC, anon;
GRANT EXECUTE ON FUNCTION public.super_admin_delete_farm(uuid) TO authenticated, service_role;